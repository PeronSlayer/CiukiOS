# Linux v6.1.100: shared DRM service layer inputs

The Linux stable v6.1.100 files the shared Linux DRM service layer of
CiukiOS (`src/kernel/drivers/video/linuxdrm`, contract
[gpu-platform-complete.md](../../docs/design/gpu-platform-complete.md)
sections 4 and 5) compiles or includes **unchanged**, plus the upstream test
suites its host tier runs (`tests/host/test_linuxdrm.py`).

- Compiled into the layer: `drivers/gpu/drm/` `drm_drv.c`, `drm_file.c`,
  `drm_ioctl.c`, `drm_auth.c`, `drm_gem.c`, `drm_vma_manager.c`, `drm_mm.c`,
  `drm_managed.c`, `drm_print.c`, `drm_vblank.c`, `drm_vblank_work.c`;
  `drivers/gpu/drm/ttm/` (every unit of its Makefile with `CONFIG_AGP`:
  `ttm_tt.c`, `ttm_bo.c`, `ttm_bo_util.c`, `ttm_bo_vm.c`, `ttm_module.c`,
  `ttm_execbuf_util.c`, `ttm_range_manager.c`, `ttm_resource.c`,
  `ttm_pool.c`, `ttm_device.c`, `ttm_sys_manager.c`, `ttm_agp_backend.c`;
  round 3); `drivers/dma-buf/` `dma-fence.c`,
  `dma-fence-array.c`, `dma-fence-chain.c`, `dma-fence-unwrap.c`,
  `dma-resv.c`; `lib/` `idr.c`, `radix-tree.c`, `xarray.c`, `rbtree.c`.
  Round 4: the KMS object core, the mode-setting units of `drm-y`
  (`drm_crtc.c`, `drm_fourcc.c`, `drm_modes.c`, `drm_edid.c`,
  `drm_displayid.c`, `drm_modeset_lock.c`, `drm_atomic.c`, `drm_bridge.c`,
  `drm_framebuffer.c`, `drm_connector.c`, `drm_blend.c`, `drm_encoder.c`,
  `drm_mode_object.c`, `drm_property.c`, `drm_plane.c`, `drm_color_mgmt.c`,
  `drm_dumb_buffers.c`, `drm_mode_config.c`, `drm_lease.c`,
  `drm_writeback.c`, `drm_client.c`, `drm_client_modeset.c`,
  `drm_atomic_uapi.c`), every unit of `drm_kms_helper-y` but
  `drm_fb_helper.c` (fbdev emulation off), `drivers/video/hdmi.c`,
  `lib/sort.c`, `lib/list_sort.c`, `lib/llist.c` and
  `drivers/i2c/algos/i2c-algo-bit.c`. Round 5: `drivers/gpu/drm/drm_gem_ttm_helper.c`
  (`drm_ttm_helper-y`, compiled once for every TTM module; with
  `include/drm/drm_gem_ttm_helper.h`) and `mm/dmapool.c` (`CONFIG_DMA_POOL`).
  fx-chromeh6 part 3: `drivers/gpu/drm/drm_pci.c` (`drm-$(CONFIG_PCI)`,
  `drivers/gpu/drm/Makefile` line 30; the PCI bus ID of
  `DRM_IOCTL_GET_UNIQUE`, `PATCHES.md`).
  `drivers/gpu/drm/ttm/ttm_agp_backend.c` is compiled from a build copy with
  the listed patch `src/kernel/drivers/video/linuxdrm/patches/0001-ttm-agp-rebind-after-unbind.patch`
  applied (`PATCHES.md`, round 5); the vendored file stays the archive's.
- Included: the DRM core headers (`include/drm/`, with `include/drm/ttm/`
  and the KMS headers `drm_vblank.c` reads), the uapi (`include/uapi/`),
  `include/linux/firmware.h`, the self-contained library headers (`list.h`,
  `kref.h`, `rbtree*.h`, `xarray.h`, `idr.h`, `radix-tree.h`,
  `dma-fence*.h`, `dma-resv.h`, ...). Kernel infrastructure headers
  (allocation, locks, waits, time, user copy) are CiukiOS glue in
  `src/kernel/drivers/video/linuxdrm/include/` instead.
- Host tests only: `drivers/gpu/drm/tests/drm_mm_test.c` (KUnit),
  `drivers/gpu/drm/lib/drm_random.[ch]`, `lib/test_xarray.c`, the dma-buf
  selftests (`selftest.[ch]`, `selftests.h`, `st-dma-fence*.c`,
  `st-dma-resv.c`), `lib/math/prime_numbers.c`, `lib/math/int_sqrt.c`.

`UPSTREAM.json` records the archive, its SHA-256 as kernel.org publishes
it, and every file's SHA-256; `SHA256SUMS` the same per-file hashes (the
host tier checks them). `NOTICE.txt` keeps each file's notice; `COPYING`
and `LICENSES/` are upstream's. `PATCHES.md` lists the build-time
adaptations (no file here is modified).
