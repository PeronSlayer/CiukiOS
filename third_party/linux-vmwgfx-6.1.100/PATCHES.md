# Linux 6.1.100 vmwgfx in CiukiOS: changes to upstream

**No upstream file is modified.** Every file here is the member of
`linux-6.1.100.tar.xz` (SHA-256
`b9aa6ec1a00f234d6c6f2d428fbb0a6bf459606c259263df978f86685b65a8b9`) at its
kernel path, byte for byte; `SHA256SUMS` lists all 104 files and
`tests/host/test_vmwgfx_port.py` verifies them. Round 1 compiles
`vmwgfx_cmd.c`, `vmwgfx_cmdbuf.c`, `vmwgfx_irq.c`, `vmwgfx_fence.c`,
`vmwgfx_devcaps.c`, `ttm_object.c`, `drivers/gpu/drm/drm_mm.c`,
`drivers/dma-buf/dma-fence.c` and `lib/rbtree.c` unchanged
(`src/kernel/drivers/video/vmwaresvga/vmwgfx/build.py`). Design:
`docs/design/f7-family-vmware-svga3d.md`, section fx-svga.

## Build configuration

| # | Item | Where | Reason |
| --- | --- | --- | --- |
| 1 | GNU C (`-std=gnu11`), `-D__KERNEL__`, `-fno-strict-aliasing`, `-fno-delete-null-pointer-checks`; for upstream units only, the warnings Linux does not enable without `W=1` are off; the vendored include trees are `-isystem` | `vmwgfx/build.py` | Linux 6.1 builds these files the same way (`Makefile`, `scripts/Makefile.extrawarn`); the glue keeps the kernel's `-Wall -Wextra -Werror` and the 4 KiB frame limit. |
| 2 | Kernel configuration seen by the headers: x86, no SMP, no `CONFIG_DRM_USE_DYNAMIC_DEBUG`, no `CONFIG_DRM_VMWGFX_MKSSTATS`, no debugfs, `IS_ENABLED()` = 0 | `vmwgfx/include/ciuki_vmwgfx_linux.h` | A minimal i686 PC configuration; nothing the round-1 units need. |
| 3 | Every `<linux/...>`, `<asm/...>`, `<trace/...>` header not vendored here resolves to a CiukiOS service header (`vmwgfx/include/`); content headers: `agp_backend.h` (the `struct agp_kern_info` fields of 6.1.100 `include/linux/agp_backend.h`, no AGP use), `dma-buf.h`, `seq_file.h`, `sync_file.h`, `ww_mutex.h`, `stackdepot.h`, `dma-fence-array.h` (includes the vendored `dma-fence.h` only), `trace/events/dma_fence.h` (no tracepoints) | `vmwgfx/include/` | The port's single-operation model (one operation under the render3d reservation); semantics follow 6.1.100, every difference is stated next to the item in `ciuki_vmwgfx_linux.h`. To be replaced by fx-gpuplat's shared `linuxdrm/include` (design S7). |

## Glue sequences (vmwgfx_drv.c is not compiled in round 1)

`device.c` reproduces the `static` steps of `vmwgfx_drv.c` in upstream order:

| # | Upstream | Difference |
| --- | --- | --- |
| 4 | `vmw_driver_load` (:845-1159) | Runs only the round-1 part: version, caps, limits, pitchlock check, `ttm_object_device_init`, `vmw_irq_install`, `vmw_fence_manager_init`, `vmw_devcaps_create`, `vmw_request_device`, `vmw_write_driver_id`. Not run (later rounds): `ttm_device_init`, `vmw_vram_manager_init`, `vmw_gmrid_man_init`, `vmw_sys_man_init`, `vmw_kms_init`, `vmw_overlay_init`, `register_pm_notifier`, `vmw_host_printf`; `has_gmr = has_mob = false`, `sm_type = VMW_SM_LEGACY`, as upstream concludes when those managers fail. `vmw_setup_pci_resources` takes the owner's claimed BARs and FIFO mapping instead of `pci_request_regions`/`devm_memremap`; a `SVGA_REG_MEM_SIZE` larger than the owner's mapping is refused with `-ENXIO`. `ttm_object_device_init` gets an empty `dma_buf_ops` (PRIME refused, item 10) instead of `vmw_prime_dmabuf_ops`. |
| 5 | `vmw_kms_init` display-unit choice (`vmwgfx_kms.c:1998-2003`) | No KMS object is created; `active_display_unit` is set from the same predicates (`vmwgfx_stdu.c:1900-1905`, `vmwgfx_scrn.c:930-936`, legacy fallback), so `vmw_supports_3d` answers as upstream would. |
| 6 | `vmw_device_init` (:430-457) | On a `vmw_fifo_create` failure the saved ENABLE/CONFIG_DONE/TRACES are restored (upstream leaves `ENABLE|HIDE`), so the display owner gets its screen back. |
| 7 | `vmw_device_fini` (:459-482) | The legacy sync loop `while (vmw_read(vmw, SVGA_REG_BUSY) != 0);` is bounded by the port's 10 s device-lockup limit with wait steps; expiry marks the device lost and the restores still run. |
| 8 | `vmw_request_device`, `vmw_request_device_late`, `vmw_release_device_early/late` (:490-614) | `vmw_dummy_query_bo_create` and otables are not run (TTM/MOB rounds). Before `vmw_cmdbuf_remove_pool` the glue calls `vmw_cmdbuf_idle` and marks a device that does not drain as lost, because `vmw_cmdbuf_remove_pool` frees the pool even after a failed idle. |
| 9 | `__vmw_svga_enable` (:1318-1331) | Called right after `vmw_request_device` when the owner's scanout is in VRAM (the Linux legacy unit/fbdev sequence); writes `SVGA_REG_ENABLE_ENABLE` without the TTM VRAM-manager bookkeeping (no TTM yet). |

## Services with different behaviour than Linux

| # | Service | Difference |
| --- | --- | --- |
| 10 | dma-buf | `dma_buf_export` returns `-ENOSYS`, `dma_buf_get` `-EBADF`, `dma_buf_fd` `-ENOSYS`: CiukiOS passes no file descriptors across the copied DEVCTL boundary, so PRIME import/export fails cleanly. |
| 11 | `BUG()` | Unwinds to the active seam entry point (`__builtin_setjmp` frame), marks the port lost and returns `-EIO`; never a kernel panic. `WARN*` logs and counts. |
| 12 | Interrupts | `pci_alloc_irq_vectors` grants one legacy INTx vector (the owner's line); `request_threaded_irq` records the handler pair and asks the owner to attach the line, else the pair is polled at every wait point. |
| 13 | Waiting | Signals never arrive (interruptible waits behave as uninterruptible); untimed `wait_event*` are bounded by the device-lockup limit; every wait ends at once on a lost device. `call_rcu`/`kfree_rcu` run at once (no reader outlives an operation). |
| 14 | DMA memory | `dma_alloc_coherent` and `dma_pool_*` take pinned contiguous memory below 4 GiB from the owner, charged against `ram_budget`; after a lost device nothing is freed (the device may still access it). |

## Copied upstream code in the glue

| # | Copy | Where | Difference |
| --- | --- | --- | --- |
| 15 | `vmw_cmd_describe` (`vmwgfx_execbuf.c:3609-3651`) | `vmwgfx/pending.c` | Needed by `vmw_cmdbuf_work_func` to skip exactly the failing command after `SVGA_CB_STATUS_COMMAND_ERROR`; identical except that a 3D command's name (`vmw_cmd_entries[]`, a static table of the not yet compiled execbuf unit, used only by `VMW_DEBUG_USER`) is the fixed string `"SVGA_3D_CMD"`. Removed when `vmwgfx_execbuf.c` is compiled (round 3). |

## Pending symbols (refused until their round)

`vmw_bo_create_kernel`, `vmw_mob_placement`, `ttm_bo_kmap`, `ttm_bo_kunmap`,
`ttm_bo_put` (round 2, TTM); `vmw_execbuf_fence_commands`,
`vmw_execbuf_copy_fence_user` (round 3, execbuf); `drm_event_reserve_init`,
`drm_event_cancel_free`, `drm_send_event_locked` (fx-gpuplat round 2,
`drm_file.c`). Each returns `-ENOSYS` (or the caller's error) and is counted;
the round-1 host scenarios assert that none is reached.
