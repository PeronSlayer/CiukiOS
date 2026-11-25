# Linux 6.1.100 vmwgfx in CiukiOS: changes to upstream

**No vendored file is modified.** Every file here is the member of
`linux-6.1.100.tar.xz` (SHA-256
`b9aa6ec1a00f234d6c6f2d428fbb0a6bf459606c259263df978f86685b65a8b9`) at its
kernel path, byte for byte; `SHA256SUMS` lists all 76 files and
`tests/host/test_vmwgfx_port.py` verifies them. One change to upstream code is
applied at build time to a copy (section "Patches"). Design:
`docs/design/f7-family-vmware-svga3d.md`, section fx-svga (S4, S13, S15).

**Round 4 (2026-11-25): a whole module of the shared Linux DRM layer.**
vmwgfx is compiled against fx-gpuplat's `linuxdrm` service header
(`src/kernel/drivers/video/linuxdrm/include/ciuki_linuxdrm.h`) with the
family overlay `vmwgfx/include/ciuki_vmwgfx_overlay.h` forced first, and
linked by `scripts/linuxdrm_combine.py` `combine_module` against the layer
object. The DRM core, TTM, GEM, fences, pages/DMA, interrupts, waits and the
quarantine are the layer's units and services
(`docs/design/gpu-platform-complete.md` sections 4, 5, 6, 12); the port's own
copies (round 2-3 `port.c` services, `drm_adapter.c`,
`ciuki_vmwgfx_linux.h` and its 120 one-line headers) are deleted. Compiled
from this import: the whole vmwgfx module except the units in "Not compiled"
(`vmwgfx_drv.c`, `_cmd`, `_cmdbuf`, `_irq`, `_fence`, `_devcaps`,
`ttm_object.c`, `_execbuf`, `_gmr`, `_ioctl`, `_resource`, `_ttm_buffer`,
`_overlay`, `_gmrid_manager`, `_bo` (patched copy), `_context`, `_surface`,
`_prime`, `_mob`, `_shader`, `_cmdbuf_res`, `_cotable`, `_so`, `_binding`,
`_simple_resource`, `_va`, `_blit`, `_validation`, `_streamoutput`,
`_system_manager`, `_gem`): 31 upstream units and 3 glue units (`glue.c`,
`pending.c`, `device.c`). `drivers/gpu/drm/drm_gem_ttm_helper.c` (with
`include/drm/drm_gem_ttm_helper.h`) was compiled here until fx-gpuplat
round 5 moved it into the layer (compiled once for every TTM module,
amendment 9 of `gpu-platform-complete.md`); both files are now shared
units. Everything this import shared
with the layer's `third_party/linux-drm-6.1.100` (byte-identical) is used
from there and no longer held here: the eight units of round 3, and in round
4 the TTM units, `ttm_module.h`, `drm_internal.h` and 58 `include/` headers
(`UPSTREAM.json` `shared_units`, checked by the test).

## Not compiled (entry points refused in `vmwgfx/pending.c`)

| Units | Reason | Refusal |
| --- | --- | --- |
| `vmwgfx_kms.c`, `vmwgfx_ldu.c`, `vmwgfx_scrn.c`, `vmwgfx_stdu.c` | KMS: decision S11.2 / fx-gpuplat D3 open; the display stays with the CiukiOS owner | `vmw_kms_init` makes only upstream's display-unit choice (`vmwgfx_kms.c:1998-2003` with the predicates of `vmwgfx_stdu.c:1900-1905` and `vmwgfx_scrn.c:930-936`), creating no mode object; CRTC walks find none (`vmw_kms_cursor_bypass_ioctl` answers as `vmwgfx_kms.c:2027-2063` does with an empty CRTC list); `DRM_VMW_UPDATE_LAYOUT`, `vmw_kms_present/readback`, suspend/resume refused (`-ENOSYS`, counted); `vmw_kms_cursor_snoop` is upstream's copy (below). |
| `vmwgfx_msg.c` | VMware backdoor port 0x5658: decision S11.5 | upstream's answers for an unavailable backdoor: `vmw_host_printf` `-ENODEV` (`vmwgfx_msg.c:501-502`), `DRM_VMW_MSG` `-EINVAL` (channel-open failure, `:580-583`), mksstat: nothing added, reset/remove-all 0, add refused, remove `-EINVAL`. |
| `vmwgfx_ttm_glue.c`, `vmwgfx_page_dirty.c` | Linux page-fault mappings; the owner maps BO pages into clients instead (`vmw_port_map`, fx-gpuplat D2). `ttm_bo_vm.c` is the layer's since its round 3 (its fault collector, doc 12.7; the module's refusal of `ttm_bo_mmap_obj` is gone) | `vmw_mmap` refused; `vmw_bo_dirty_add` refuses with `-ENOMEM` (coherent surfaces and coherent validation fail as upstream reports it, `vmwgfx_surface.c:1525-1531`, `vmwgfx_validation.c:605-612`); the other `vmw_bo_dirty_*` are reachable only with `vbo->dirty` set and are `BUG()` (contained). |
| `drivers/dma-buf/sync_file.c` | no fence file descriptors | the overlay: `sync_file_get_fence` returns NULL (`EXECBUF` with an imported fence fd fails with upstream's `-EINVAL`); `get_unused_fd_flags` answers `-EMFILE` before anything is created (an exported fence fd fails before submitting). |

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
| 1 | GNU C (`-std=gnu11`), `-D__KERNEL__`, `-fno-strict-aliasing`, `-fno-strict-overflow`, `-fno-delete-null-pointer-checks` (the layer's flags); for upstream units only, the warnings Linux does not enable without `W=1` are off, plus `-Wno-macro-redefined` (item 3); the layer's include path first, then this import's `drivers/gpu/drm/vmwgfx` and `include/` as `-isystem`; `-iquote` the layer tree's `include/uapi/drm` (`vmwgfx_drm.h` includes `"drm.h"` from its own directory, whose copy is the layer's) | `vmwgfx/build.py` | Linux 6.1 builds these files the same way (`Makefile`, `scripts/Makefile.extrawarn`); the glue keeps the kernel's `-Wall -Wextra -Werror` and the 4 KiB frame limit. `CIUKI_LDRM_UNIT=<unit>` names the unit's `module_init` entry (`ldrm_init_vmwgfx_drv`). |
| 2 | Kernel configuration seen by the headers | the layer's `include/generated/autoconf.h` | The layer's (x86, no SMP, `CONFIG_DRM_TTM`, no debugfs). |
| 3 | `include/ciuki_vmwgfx_overlay.h` is forced first (`-include`) on every unit of the module; it includes the layer's header and adds only what the layer lacks (items 4, 9, 17-24); `include/linux/{suspend,cc_platform,hashtable,platform_device,rbtree_latch,time,version}.h` (`fb.h`, `sync_file.h` and `dmapool.h` are the layer's since fx-gpuplat rounds 4-5) and `generated/utsrelease.h` (`UTS_RELEASE "6.1.100"`) are its only headers | `vmwgfx/include/` | A unit that `#define`s `pr_fmt` before its includes (`ttm_object.c:45`) now redefines the layer's default after it (warning silenced); its definition applies to its code, as upstream. |
| 4 | Module parameters: the overlay's `module_param_named` gives each parameter an accessor `ciuki_vmw_param_<name>()`; the probe glue sets `force_coherent=1` before `module_init` | overlay, `device.c` | Same effect as the command line `vmwgfx.force_coherent=1` (`vmwgfx_drv.c:277-278`, `vmw_dma_select_mode` `:654-677`): TTM pages come from the layer's coherent DMA service (`ttm_pool` `use_dma_alloc`); the module never builds a scatter-gather table (item 21). |
| 5 | `__fls(0)` returns 0 | the layer (doc 12.3) | `ttm_pool_alloc`'s loop step (`ttm_pool.c:446-448`). |

## Seam and bring-up (`device.c`)

| # | Upstream | CiukiOS |
| --- | --- | --- |
| 6 | PCI core binding: `drm_module_pci_driver(vmw_pci_driver)` (`vmwgfx_drv.c:1654`) registers the driver; the PCI core calls `vmw_probe` (`:1610-1652`) for a matching function; at unbind the driver core runs `remove` and `devres_release_all` | `vmw_port_create` binds `struct linuxdrm_module` "vmwgfx" with `linuxdrm_bind` (owner: BAR0 I/O, BAR1 VRAM + mapping, BAR2 FIFO + mapping, line, budget). Its probe glue runs the generated `module_init`, matches the owner's function against `vmw_pci_id_list` (`pci_match_one_device` rules) and calls the registered probe once with a `pci_dev` whose `struct device` is a child of the layer's parent device; `devm_drm_dev_alloc` and `drm_dev_register` are the layer's upstream units, which record the registered device. `vmw_port_destroy` runs `linuxdrm_unbind`; its remove glue calls `vmw_remove` (`:1390-1396`), `devres_release_all` of the function (the layer's `ldrm_devres_release_all`) and `module_exit`. `devm_memremap`/`ioremap` are the layer's, which map only inside the owner's BARs. The module record's `driver` is a stand-in: vmwgfx's `struct drm_driver` is `static` in `vmwgfx_drv.c`, and the layer reads `module->driver` only in its generic probe, which a module with its own probe never runs. |
| 7 | — | Read-only preflight before any write: `pci_resources`, `svga_id`, `no_pitchlock` (upstream's "Hardware has no pitchlock"), `no_svga3d`, `fifo_mapping` (`SVGA_REG_MEM_SIZE` larger than the owner's FIFO mapping; `vmw_driver_load` addresses that many bytes of BAR2, `:907`). |
| 8 | `vmw_device_init` leaves `ENABLE|HIDE` when `vmw_fifo_create` fails (`:430-457`) | The seam reads ENABLE/CONFIG_DONE/TRACES before the bind and writes them back (with `IRQMASK` 0) when the probe `BUG()`s or hangs, or the device is lost later, so the owner gets its screen back. |
| 9 | `vmw_device_fini`'s `while (vmw_read(vmw, SVGA_REG_BUSY) != 0);` (`:465-467`) | The overlay's `inl` (`glue.c`): a BUSY read that stays set takes one layer wait step each time; BUSY set for the layer's untimed-wait bound (10 s) is a hung device (`ldrm_hang`: quarantine, unwind, everything retained). Upstream code unchanged. |
| 10 | `vmw_cmdbuf_remove_pool` frees the pool after a failed `vmw_cmdbuf_idle` (`vmwgfx_cmdbuf.c:1377-1393`); TTM frees GMR/MOB-bound pages at release | Before the driver's `remove`, the remove glue waits for the device to go idle within upstream's own 10 s bound (`vmw_cmdbuf_idle`, or `vmw_fallback_wait` on FIFO hosts); a device that does not is a hung device (`ldrm_hang`), so no page it may still access returns to the kernel. |
| 11 | Legacy display unit pins its framebuffer at the start of VRAM (`vmw_bo_pin_in_start_of_vram`, `vmwgfx_bo.c:186-236`) | The owner's scanout (`vmw_port_config.scanout_bytes` at VRAM offset 0) is reserved the same way after the probe, released before `remove`. |
| 12 | Clients open `/dev/dri/card0` or `renderD128` (`drm_stub_open` → `drm_open`), issue `ioctl`s through `vmw_unlocked_ioctl` → `drm_ioctl`, `mmap` BOs (`vmw_mmap`, faults) | Clients are files of the layer (`linuxdrm_open(render)`, `linuxdrm_ioctl`, `linuxdrm_close`; the kernel: `linuxdrm_ciuki_driver`); `vmw_port_map` (a layer file; `linuxdrm_drm_file`) performs `vmw_bo_vm_lookup` (`vmwgfx_ttm_glue.c:31-65`) and the steps of `ttm_bo_vm_fault_reserved` (`ttm_bo_vm.c:186-289`) for the whole object and returns its pages' bus addresses (`ttm_tt.dma_address`), or the BO's own aperture range with `iomem` set for a VRAM-resident BO (decision S11.7). |

## DRM core files neither the layer nor the module compiles (`glue.c`)

The part of the round 2-3 `drm_adapter.c` the layer's round 3 does not cover;
each goes when the layer compiles the upstream file (`combine_module` then
refuses the duplicate name).

| # | Upstream | CiukiOS |
| --- | --- | --- |
| 13 | `drm_aperture.c` `drm_aperture_remove_conflicting_pci_framebuffers` | 0: no firmware framebuffer driver is registered with an aperture (the display owner lends the device). |
| 14 | `drm_nomodeset.c` `drm_firmware_drivers_only`; `drm_sysfs.c` `drm_sysfs_hotplug_event` | false (no `nomodeset`); no uevent listeners. |
| 15 | `drm_framebuffer.c` `drm_framebuffer_lookup`, `drm_mode_object.c` `drm_mode_object_put`, `drm_modeset_lock.c` `drm_modeset_lock_all/unlock_all` | Empty mode-object registry (KMS units not compiled, D3 (b)): the lookup returns NULL (`vmw_present_ioctl`/`vmw_present_readback_ioctl` answer upstream's `-ENOENT`); the locks are bookkeeping. |
| 16 | `drm_prime.c` `drm_prime_pages_to_sg`; `drivers/dma-buf/dma-buf.c` `dma_buf_export`, `dma_buf_fd`, `dma_buf_get` | `-EOPNOTSUPP`/`-EBADF`: no cross-process buffer sharing; the layer refuses the PRIME ioctls before dispatch (doc 4.2), so these are reachable only from a future caller. |

## Family overlay services (`glue.c`; `include/ciuki_vmwgfx_overlay.h`)

| # | Service | Difference from Linux |
| --- | --- | --- |
| 17 | `dma_pool` (`mm/dmapool.c`) | Moved into the layer in fx-gpuplat round 5: the layer compiles the unchanged upstream `mm/dmapool.c` over its `dma_alloc_coherent` (`gpu-platform-complete.md` 14.3); the overlay's copy and `include/linux/dmapool.h` are gone. |
| 18 | `inl`/`outl` | The owner's 16 SVGA ports only (`vmw_port_io`); the BUSY bound of item 9. |
| 19 | PCI function | `pci_alloc_irq_vectors` grants one legacy INTx vector, `pci_irq_vector` the owner's line (0: the layer's polled mode N9, `request_irq` still succeeds); `pci_set_master` asks the owner (`vmw_port_io.bus_master`); regions and `pcim_enable_device` are the owner's; PCI power management refused (`-ENOSYS`), PM notifiers not registered (no suspend on CiukiOS yet). |
| 20 | `linux/hashtable.h`, RCU variants | Upstream's macros; `hash_*_rcu` are the plain list operations: the layer runs one operation at a time and defers RCU callbacks to its grace points, so no reader runs concurrently with a writer. |
| 21 | scatterlist page iterators | Upstream's structures and iterators; `sg_alloc_table_from_pages_segment` refused with a record (`vmw_dma_map_bind/populate` are never selected, item 4). |
| 22 | `DEFINE_WAIT`/`prepare_to_wait`/`finish_wait`/`autoremove_wake_function` (`kernel/sched/wait.c`) | Upstream's semantics on the layer's wait queues and task state (`vmw_fallback_wait`). |
| 23 | Small helpers | `get_count_order`, `atomic_long_inc_not_zero`, `ktime_get_ts64`, `memdup_array_user`, `PFN_ALIGN`, `__KERNEL_DIV_ROUND_UP`, `cc_platform_has` (false), `dma_get_max_seg_size` (64 KiB default), `dma_set_max_seg_size` (`-EIO`: no `dma_parms`, as Linux answers), `LINUX_VERSION_*`, `KBUILD_MODNAME`. |
| 24 | Lost device (decision S11.12, design S14.5) | The layer's quarantine (doc 4.5, section 6): an upstream `BUG()` or an untimed wait that reaches 10 s quarantines the device; the request that found it answers `-EIO` (BUG) or `-ETIMEDOUT` (hung wait), every later entry `-EIO`, files and memory stay retained, no restart code reaches a caller (the layer delivers no signals). Round 3's `-EIO` for the hung request itself and the release of the file after a loss are not reproduced (design S15.4, decision R4-1). |

## Copied upstream code in the glue

| # | Copy | Where |
| --- | --- | --- |
| 25 | `vmw_kms_cursor_snoop` (`vmwgfx_kms.c:270-357`), unchanged | `vmwgfx/pending.c` (the legacy cursor snooper; KMS unit not compiled) |
| 26 | (fx-gpuplat round 5: the `dma_pool` copy of item 17 is gone; the layer compiles `mm/dmapool.c`) | |

The round 2-3 copies of the DRM event queue and `drm_ioctl.c` functions are gone with `drm_adapter.c`: the layer compiles those upstream units.

## Round 3 glue (fx-svga round 3, 2026-11-25)

| # | Upstream | CiukiOS |
| --- | --- | --- |
| 27 | Buffer-object framebuffers on screen objects: `vmw_kms_sou_do_bo_dirty` (`vmwgfx_scrn.c:1211-1250`) with `do_bo_define_gmrfb` (`:950-980`), `vmw_sou_bo_clip` (`:1172-1190`), `vmw_kms_helper_validation_finish` (`vmwgfx_kms.c:2475-2499`); screen objects need `has_gmr` and `SVGA_CAP_SCREEN_OBJECT_2` (`vmw_kms_sou_init_display`, `vmwgfx_scrn.c:925-940`) | `vmw_port_present` (`device.c`, the module side of `CG_DRM_IOCTL_PRESENT`, decision S11.2): the same steps for one clip of a client's linear BO, onto screen 0 = the mode the display owner set with the legacy registers (`svga_reg.h`, `SVGA_CMD_DEFINE_SCREEN`: the GFB mode registers redefine screen #0), at the owner's position; no screen object is defined (KMS units not compiled, fx-gpuplat D3 (b)); the call waits for the fence (the device has read the BO when it returns); `-EOPNOTSUPP` without screen objects. |
| 28 | — | Round 3: untimed waits reaching the device-lockup bound mark the device lost; restart codes never leave the seam. Round 4: the layer's quarantine (item 24). |

