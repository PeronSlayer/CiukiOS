# Linux 6.1.100 vmwgfx in CiukiOS: changes to upstream

**No vendored file is modified.** Every file here is the member of
`linux-6.1.100.tar.xz` (SHA-256
`b9aa6ec1a00f234d6c6f2d428fbb0a6bf459606c259263df978f86685b65a8b9`) at its
kernel path, byte for byte; `SHA256SUMS` lists all 155 files and
`tests/host/test_vmwgfx_port.py` verifies them. One change to upstream code is
applied at build time to a copy (section "Patches"). Design:
`docs/design/f7-family-vmware-svga3d.md`, section fx-svga (S4, S13).

Compiled unchanged since round 2 (`src/kernel/drivers/video/vmwaresvga/vmwgfx/build.py`):
the whole vmwgfx module except the units listed in "Not compiled"
(`vmwgfx_drv.c`, `_cmd`, `_cmdbuf`, `_irq`, `_fence`, `_devcaps`,
`ttm_object.c`, `_execbuf`, `_gmr`, `_ioctl`, `_resource`, `_ttm_buffer`,
`_overlay`, `_gmrid_manager`, `_bo` (patched copy), `_context`, `_surface`,
`_prime`, `_mob`, `_shader`, `_cmdbuf_res`, `_cotable`, `_so`, `_binding`,
`_simple_resource`, `_va`, `_blit`, `_validation`, `_streamoutput`,
`_system_manager`, `_gem`), the TTM core (`ttm_tt.c`, `ttm_bo.c`,
`ttm_bo_util.c`, `ttm_module.c`, `ttm_execbuf_util.c`,
`ttm_range_manager.c`, `ttm_resource.c`, `ttm_pool.c`, `ttm_device.c`,
`ttm_sys_manager.c`), the DRM GEM core (`drm_gem.c`, `drm_vma_manager.c`,
`drm_gem_ttm_helper.c`, `drm_mm.c`), `drivers/dma-buf/dma-fence.c`,
`dma-fence-array.c`, `dma-fence-chain.c`, `dma-resv.c` and `lib/rbtree.c`:
54 translation units with the glue. Since round 3 those eight shared units
(all but `drm_gem_ttm_helper.c`) are compiled from fx-gpuplat's
`third_party/linux-drm-6.1.100` (byte-identical) and this import no longer
holds copies (design S7).

## Not compiled (entry points refused in `vmwgfx/pending.c`)

| Units | Reason | Refusal |
| --- | --- | --- |
| `vmwgfx_kms.c`, `vmwgfx_ldu.c`, `vmwgfx_scrn.c`, `vmwgfx_stdu.c` | KMS: decision S11.2 / fx-gpuplat D3 open; the display stays with the CiukiOS owner | `vmw_kms_init` makes only upstream's display-unit choice (`vmwgfx_kms.c:1998-2003` with the predicates of `vmwgfx_stdu.c:1900-1905` and `vmwgfx_scrn.c:930-936`), creating no mode object; CRTC walks find none (`vmw_kms_cursor_bypass_ioctl` answers as `vmwgfx_kms.c:2027-2063` does with an empty CRTC list); `DRM_VMW_UPDATE_LAYOUT`, `vmw_kms_present/readback`, suspend/resume refused (`-ENOSYS`, counted); `vmw_kms_cursor_snoop` is upstream's copy (below). |
| `vmwgfx_msg.c` | VMware backdoor port 0x5658: decision S11.5 | upstream's answers for an unavailable backdoor: `vmw_host_printf` `-ENODEV` (`vmwgfx_msg.c:501-502`), `DRM_VMW_MSG` `-EINVAL` (channel-open failure, `:580-583`), mksstat: nothing added, reset/remove-all 0, add refused, remove `-EINVAL`. |
| `vmwgfx_ttm_glue.c`, `vmwgfx_page_dirty.c`, `drivers/gpu/drm/ttm/ttm_bo_vm.c` | Linux page-fault mappings; the owner maps BO pages into clients instead (`vmw_port_map`, fx-gpuplat D2) | `vmw_mmap`, `ttm_bo_mmap_obj` refused; `vmw_bo_dirty_add` refuses with `-ENOMEM` (coherent surfaces and coherent validation fail as upstream reports it, `vmwgfx_surface.c:1525-1531`, `vmwgfx_validation.c:605-612`); the other `vmw_bo_dirty_*` are reachable only with `vbo->dirty` set and are `BUG()` (contained). |
| `drivers/dma-buf/sync_file.c` | no fence file descriptors | `sync_file_get_fence` returns NULL: `EXECBUF` with an imported fence fd fails with upstream's `-EINVAL`. |

## Patches (applied by `build.py` to a copy in `build/external/linux-vmwgfx-6.1.100-ciuki/`)

`src/kernel/drivers/video/vmwaresvga/vmwgfx/patches/*.patch`, unified diffs
against the vendored tree, applied with `patch --fuzz=0`; `build.py`
`PATCHES` names the unit each patch applies to.

| # | Patch | Upstream defect | Change |
| --- | --- | --- | --- |
| P1 | `0001-kernel-bo-gem-release.patch` (`vmwgfx_bo.c`) | `vmw_bo_create_kernel` initialises the BO's GEM base with `drm_gem_private_object_init` (its `dma_resv` included, `vmwgfx_bo.c:430-434`), but its destructor `vmw_bo_default_destroy` (`:397-400`) only `kfree`s it: the fence list of every kernel BO fenced before destruction (object tables, `vmwgfx_mob.c:193-238` and `:328-348`; the MOB page tables, `:574`) and the fences in it leak at each unload. Found by the host scenario `gb` (4 × (120 + 72) bytes per unload). Linux 6.3 removes raw kernel BOs (commit 668b206601c5, "drm/vmwgfx: Stop using raw ttm_buffer_object's"); it is not in 6.1.y. | `vmw_bo_default_destroy` calls `drm_gem_object_release(&bo->base)` before `kfree`, as `vmw_bo_bo_free` (`:385-394`) does for every other vmwgfx BO. |

## Build configuration

| # | Item | Where | Reason |
| --- | --- | --- | --- |
| 1 | GNU C (`-std=gnu11`), `-D__KERNEL__`, `-fno-strict-aliasing`, `-fno-delete-null-pointer-checks`; for upstream units only, the warnings Linux does not enable without `W=1` are off; the vendored include trees (incl. `drivers/gpu/drm` for `drm_internal.h`) are `-isystem` | `vmwgfx/build.py` | Linux 6.1 builds these files the same way (`Makefile`, `scripts/Makefile.extrawarn`); the glue keeps the kernel's `-Wall -Wextra -Werror` and the 4 KiB frame limit (copied upstream blocks in the glue are wrapped in `#pragma GCC diagnostic ignored "-Wsign-compare"`). |
| 2 | Kernel configuration seen by the headers: x86, no SMP, no `CONFIG_DRM_USE_DYNAMIC_DEBUG`, no `CONFIG_DRM_VMWGFX_MKSSTATS`, no debugfs, `IS_ENABLED()` = 0 | `vmwgfx/include/ciuki_vmwgfx_linux.h` | A minimal i686 PC configuration. |
| 3 | Every `<linux/...>`, `<asm/...>`, `<trace/...>`, `generated/` header not vendored here resolves to a CiukiOS service header (`vmwgfx/include/`, 103 `linux/` headers); content headers: `agp_backend.h`, `dma-buf.h`, `seq_file.h`, `sync_file.h`, `ww_mutex.h`, `stackdepot.h`, `trace/events/dma_fence.h` (no tracepoints) | `vmwgfx/include/` | The port's single-operation model; semantics follow 6.1.100, every difference is stated next to the item in `ciuki_vmwgfx_linux.h`. To be replaced by fx-gpuplat's shared `linuxdrm/include` (design S7, S13.6). |
| 4 | Module parameters: `module_param_named` gives each parameter an accessor `ciuki_vmw_param_<name>()`; the port sets `force_coherent=1` before `module_init` | `ciuki_vmwgfx_linux.h`, `device.c` | Same effect as the command line `vmwgfx.force_coherent=1` (`vmwgfx_drv.c:277-278`, `vmw_dma_select_mode` `:654-677`): TTM pages come from the owner's coherent DMA service; the port has no scatter-gather mapping (`vmw_dma_map_populate` would need `sg_alloc_table_from_pages_segment`/`dma_map_sgtable`, refused). |
| 5 | `__fls(0)` returns 0 | `ciuki_vmwgfx_linux.h` | `include/asm-generic/bitops/__fls.h` semantics; `ttm_pool_alloc` evaluates `__fls(num_pages)` once more with 0 pages in its loop step right before the loop ends (`ttm_pool.c:446-448`); the x86 `bsr` result there is undefined and unused. |

## Seam and bring-up (`device.c`)

| # | Upstream | CiukiOS |
| --- | --- | --- |
| 6 | PCI core binding: `drm_module_pci_driver(vmw_pci_driver)` (`vmwgfx_drv.c:1654`) registers the driver; the PCI core calls `vmw_probe` (`:1610-1652`) for a matching function | `vmw_port_create` runs the generated `module_init`, matches the owner's function against `vmw_pci_id_list` (`pci_match_one_device` rules) and calls the registered probe once; `vmw_port_destroy` calls the driver's `remove` (`vmw_remove` `:1390-1396`), then the devres release of the `drm_device` (`ciuki_vmw_drm_release`) and `module_exit`. The owner's BARs are the `pci_dev` resources (BAR0 I/O, BAR1 VRAM, BAR2 FIFO); `devm_memremap`/`ioremap` return the owner's mappings. |
| 7 | — | Read-only preflight before any write: the round-1 refusals (`pci_resources`, `svga_id`, `no_pitchlock` = upstream's "Hardware has no pitchlock", `no_svga3d`) plus `fifo_mapping`: `SVGA_REG_MEM_SIZE` larger than the owner's FIFO mapping (`vmw_driver_load` addresses that many bytes of BAR2, `:907`; Linux maps the whole BAR). |
| 8 | `vmw_device_init` leaves `ENABLE|HIDE` when `vmw_fifo_create` fails (`:430-457`) | The port reads ENABLE/CONFIG_DONE/TRACES before the probe and writes them back when the probe fails or `BUG()`s, so the owner gets its screen back. |
| 9 | `vmw_device_fini`'s `while (vmw_read(vmw, SVGA_REG_BUSY) != 0);` (`:465-467`) | Bounded in the I/O service (`port.c` `ciuki_vmw_inl`): a BUSY read that stays set takes a wait step each time and, past the 10 s device-lockup limit, marks the device lost (BUSY then reads 0 so the restores run). Upstream code unchanged. |
| 10 | `vmw_cmdbuf_remove_pool` frees the pool after a failed `vmw_cmdbuf_idle` (`vmwgfx_cmdbuf.c:1377-1393`); TTM frees GMR/MOB-bound pages at release | Before the driver's `remove`, the port waits for the device to go idle within upstream's own 10 s bound (`vmw_cmdbuf_idle`, or `vmw_fallback_wait` on FIFO hosts) and marks a device that does not as lost, so no page the device may still access returns to the owner (item 17). |
| 11 | Legacy display unit pins its framebuffer at the start of VRAM (`vmw_bo_pin_in_start_of_vram`, `vmwgfx_bo.c:186-236`) | The owner's scanout (`vmw_port_config.scanout_bytes` at VRAM offset 0) is reserved the same way: a VRAM BO pinned at the start of VRAM after the probe, released before `remove`. |
| 12 | Clients open `/dev/dri/card0` or `renderD128` (`drm_stub_open` → `drm_open`), issue `ioctl`s through `vmw_unlocked_ioctl` → `drm_ioctl`, `mmap` BOs (`vmw_mmap`, faults) | `vmw_port_open(render)` (round 3: `linuxdrm_open`'s flag and polarity) opens the render minor when `render` is nonzero, else the primary minor; `vmw_port_ioctl` runs the driver's own `unlocked_ioctl` with the kernel's copy of the argument as `drm_ioctl`'s `copy_from_user`/`copy_to_user` window and the caller's accessors for every other user pointer; `vmw_port_map` performs `vmw_bo_vm_lookup` (`vmwgfx_ttm_glue.c:31-65`) and the steps of `ttm_bo_vm_fault_reserved` (`ttm_bo_vm.c:186-289`) for the whole object and returns its pages' bus addresses, or the BO's own aperture range with `iomem` set for a VRAM-resident BO (owner's D2 policy). |

## linuxdrm adapter (`drm_adapter.c`; replaced by fx-gpuplat's `linuxdrm` when the port binds through it)

The subset of the DRM core vmwgfx calls, each function copied from or reduced
to the upstream lines its comment cites (`drm_drv.c`, `drm_file.c`,
`drm_ioctl.c`, `drm_auth.c`, `drm_managed.c`, `drm_prime.c`, `drm_cache.c`,
`drm_print.c`, `drm_framebuffer.c`):

| # | Upstream | Difference |
| --- | --- | --- |
| 13 | `__devm_drm_dev_alloc`/`drm_dev_init`, `drm_dev_register/unregister`, `drm_dev_enter/exit`, `drm_managed.c` | One device per boot (one display owner); primary and render minors without chrdev/sysfs registration (CiukiOS's device node is the render3d service); an anonymous inode without a mapping (client mappings are the owner's); `drm_gem_init` upstream; the devres action is the port's `ciuki_vmw_drm_release`, run after `remove`; no hot-unplug (`drm_dev_enter` checks `unplugged`). `drm_aperture_remove_conflicting_pci_framebuffers` returns 0 (the owner hands over the framebuffer), `drm_firmware_drivers_only` false, hotplug uevents dropped. |
| 14 | `drm_open`/`drm_file_alloc`/`drm_release`/`drm_file_free`, `drm_master_open`, `drm_auth.c` | `authenticated` is true (a DRM file exists only for a client holding the render3d lease, fx-gpuplat 4.2); the master follows upstream `drm_master_open` (`drm_auth.c:333-352`; round 3): the first primary client becomes the master (one shared `drm_master`, `vmw_master_set/drop` called as upstream), later primary clients hold a reference of it, render clients none; release order upstream's (events, GEM handles, master, `postclose`). `drm_read` refused and `drm_poll` 0: CiukiOS clients do not read DRM events from a file; the event queue itself (`drm_event_reserve_init(_locked)`, `drm_event_cancel_free`, `drm_send_event_locked`, `drm_events_release`, `drm_file.c:205-227`, `:686-845`) is upstream's copy, with the reader wake-up as a plain wake-up. |
| 15 | `drm_ioctl.c` | `drm_ioctl`, `drm_ioctl_kernel`, `drm_ioctl_permit`, `drm_ioctl_flags`, `drm_copy_field`, `drm_version` upstream; the core table is the render subset (`VERSION`, `GET_CAP`, `SET_CLIENT_CAP` refused `-EOPNOTSUPP`, `GEM_CLOSE`, `PRIME_*` refused `-EOPNOTSUPP`; other core numbers have no function: `-EINVAL`); `drm_getcap` answers the non-KMS capabilities only (no mode objects). |
| 16 | `drm_framebuffer_lookup`, `drm_mode_object_put`, `drm_modeset_lock_all/unlock_all`, `drm_prime_remove_buf_handle`, `drm_prime_pages_to_sg`, `drm_memcpy_from_wc`, `drm_print_bits`, debug printers | No mode object exists: the lookup returns NULL (`vmw_present_ioctl`/`vmw_present_readback_ioctl` answer upstream's `-ENOENT`); the locks are bookkeeping; PRIME has no buffers; `drm_memcpy_from_wc` is the upstream non-SSE4.1 fallback (plain copy); `drm.debug` is 0 (host tests can raise it). |

## Services with different behaviour than Linux (`port.c`)

| # | Service | Difference |
| --- | --- | --- |
| 17 | DMA memory | `dma_alloc_coherent`/`dma_alloc_attrs` and `dma_pool_*` take pinned contiguous memory below 4 GiB from the owner, charged against `ram_budget`; single pages get a `struct page` (`virt_to_page`/`page_address`/`alloc_page` work on them; `virt_to_page` of any other address is a contained `BUG`); multi-page requests with `DMA_ATTR_NO_WARN` (TTM's opportunistic higher orders, `ttm_pool.c:101-110`) are refused so the pool uses order 0; after a lost device nothing is freed. |
| 18 | Memory size | `si_meminfo` reports twice the owner's budget, so TTM's global page limit (`ttm_global_init`: half of RAM) equals the budget (fx-gpuplat 4.4). No swap: `shmem_file_setup` fails, `ttm_bo_swapout` cannot move pages out. |
| 19 | Mappings | `vmap` of more than one page goes through the owner (`vmw_port_io.vmap`); `ioremap`/`memremap` return the owner's BAR1/BAR2 mappings only; `unmap_mapping_range` (TTM `ttm_bo_unmap_virtual` on moves and release) calls the owner's `unmap` to revoke client mappings. |
| 20 | User memory | `copy_from_user`/`copy_to_user` resolve the ioctl argument itself to the kernel's copy and every other user pointer to the caller's accessors (`vmw_port_user`); return values are Linux's. |
| 21 | dma-buf | `dma_buf_export` `-ENOSYS`, `dma_buf_get` `-EBADF`, `dma_buf_fd` `-ENOSYS`: no file descriptors cross the DEVCTL boundary, so PRIME fails cleanly; scatter-gather tables refused. |
| 22 | `BUG()` | Unwinds to the active seam entry point (`__builtin_setjmp` frame), marks the port lost and returns `-EIO`; never a kernel panic. `WARN*` logs and counts. |
| 23 | Interrupts | `pci_alloc_irq_vectors` grants one legacy INTx vector (the owner's line); `request_threaded_irq` records the handler pair and asks the owner to attach the line, else the pair is polled at every wait point. |
| 24 | Waiting | Signals never arrive (interruptible waits behave as uninterruptible); untimed `wait_event*` are bounded by the device-lockup limit, and (round 3, decision S11.12) one that reaches it marks the device lost (`ciuki_vmw_wait_expired`): the device made no progress for 10 s of its time, the bound upstream itself applies in `vmw_cmdbuf_idle`; every wait ends at once on a lost device. `vmw_port_ioctl` answers `-EIO` on a lost device and turns a kernel-internal restart code (`-ERESTARTSYS` .. `-ERESTART_RESTARTBLOCK`) into `-EINTR`, as Linux's syscall exit does for an interrupted call (`arch/x86/kernel/signal.c` `handle_signal`); before round 3 a wedged host gave the client `-ERESTARTSYS` (512) after 10 s (host scenario `wedged-client`). `call_rcu`/`kfree_rcu` run at once (no reader outlives an operation). |

## Copied upstream code in the glue

| # | Copy | Where |
| --- | --- | --- |
| 25 | `vmw_kms_cursor_snoop` (`vmwgfx_kms.c:270-357`), unchanged | `vmwgfx/pending.c` (the legacy cursor snooper; KMS unit not compiled) |
| 26 | DRM event queue (`drm_file.c:205-227`, `:686-845`), `drm_ioctl.c` functions (item 15) | `vmwgfx/drm_adapter.c` |

The round-1 copy of `vmw_cmd_describe` is gone: `vmwgfx_execbuf.c` is compiled.

## Round 3 glue (fx-svga round 3, 2026-11-25)

| # | Upstream | CiukiOS |
| --- | --- | --- |
| 27 | Buffer-object framebuffers on screen objects: `vmw_kms_sou_do_bo_dirty` (`vmwgfx_scrn.c:1211-1250`) with `do_bo_define_gmrfb` (`:950-980`), `vmw_sou_bo_clip` (`:1172-1190`), `vmw_kms_helper_validation_finish` (`vmwgfx_kms.c:2475-2499`); screen objects need `has_gmr` and `SVGA_CAP_SCREEN_OBJECT_2` (`vmw_kms_sou_init_display`, `vmwgfx_scrn.c:925-940`) | `vmw_port_present` (`device.c`, the module side of `CG_DRM_IOCTL_PRESENT`, decision S11.2): the same steps for one clip of a client's linear BO, onto screen 0 = the mode the display owner set with the legacy registers (`svga_reg.h`, `SVGA_CMD_DEFINE_SCREEN`: the GFB mode registers redefine screen #0), at the owner's position; no screen object is defined (KMS units not compiled, fx-gpuplat D3 (b)); the call waits for the fence (the device has read the BO when it returns); `-EOPNOTSUPP` without screen objects. |
| 28 | — | Untimed waits reaching the device-lockup bound mark the device lost; restart codes never leave `vmw_port_ioctl` (item 24). |

