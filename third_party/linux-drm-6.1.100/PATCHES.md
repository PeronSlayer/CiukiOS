# Changes to Linux v6.1.100 for the shared DRM layer

R300 Round 13 continuation 12, listed shared-layer addition: `mem.c` retains
the physical interval, device and platform's applied cache result for every
I/O map. Private `linuxdrm_iomap_query` describes contained live intervals
inside a serialized operation, preserving outputs on error and rejecting
device loss/quarantine, overflow, missing provenance, WB/unknown types or a
weaker-than-requested type. Appended optional `linuxdrm_owner.io_query`
attests owner/whole-BAR maps; missing callbacks truthfully refuse queries
without changing old mapping behavior. Physical results are checked against
the layer record. No upstream bytes/patches change; family contract 21.19
and gpu-platform-complete.md document lifetimes and research.

**No vendored byte is changed**: every file of this directory equals the
member of the same path in `linux-6.1.100.tar.xz` (`UPSTREAM.json`; the host
tier `tests/host/test_linuxdrm.py` checks `SHA256SUMS`). The adaptations
below live outside these files, in `src/kernel/drivers/video/linuxdrm/`
(CiukiOS platform glue, GPL-2.0-only) and in the build. Since round 5 the TTM AGP unit, and since fx-nvops the encoder slave unit,
are compiled with listed error/lifetime changes (item 35 and the I2C continuation: patches applied
exactly to a copy in `build/external/linux-drm-6.1.100-ciuki`, never to the
vendored file).

## Build

1. Every unit is compiled with `-std=gnu11 -D__KERNEL__
   -fno-delete-null-pointer-checks -fno-strict-overflow` (Linux v6.1.100
   `Makefile` KBUILD_CFLAGS; `-fno-strict-aliasing` is already in the
   CiukiOS kernel flags), with `-DCIUKI_LDRM_UNIT=<unit>`. The kernel's
   `-Wall -Wextra -Werror` stay; the warnings the unmodified sources raise
   are disabled for the upstream units only (`linuxdrm/build.py` `flags()`).
2. `include/generated/autoconf.h` (glue) is the configuration: CONFIG_X86,
   CONFIG_X86_32 (the kernel) or CONFIG_X86_64/CONFIG_64BIT (host tests),
   NR_CPUS 1, HZ 1000, PCI, MMU, DRM, DMA_SHARED_BUFFER; everything else
   off (no SMP, lockdep, DRM_LEGACY, fbdev emulation, debugfs, dynamic
   debug, tracepoints, module unloading).
3. Kernel infrastructure headers resolve to one-line glue headers that
   include `include/ciuki_linuxdrm.h` (114 `linux/`, 12 `asm/` names); the
   vendored declaration headers are found after them on the include path.
   `trace/events/dma_fence.h` is glue: the seven dma_fence tracepoints are
   no-ops (tracepoints are registration, doc section 3).
4. `ciuki_linuxdrm.h` renames the struct tag `drm_driver` to
   `drm_driver_linux` for every Linux unit (CiukiOS owns
   `struct drm_driver` in `src/kernel/drivers/video/drm/drm.h`; tags are
   not linker symbols).
5. `scripts/linuxdrm_combine.py` links the layer into one relocatable
   object whose only global names keep the `linuxdrm_*` seam; every Linux
   name is renamed into the `linuxdrm__` namespace there and in each whole
   module that links against it (`combine_module`).

## Semantics provided by the glue (doc sections 4–6)

6. One layer operation at a time (render3d service reservation); spinlocks,
   mutexes, rwlocks, rw_semaphores and ww_mutexes are ownership checks: a
   self-deadlock that Linux would spin or sleep on forever is `BUG()`.
   ww_mutex follows wait-die (the younger context gets `-EDEADLK`).
7. `BUG()`/`BUG_ON()` quarantine the bound device and unwind to the seam
   entry (`-EIO`); never a panic. `WARN*()` record and continue.
8. Untimed waits (`MAX_SCHEDULE_TIMEOUT`, `wait_event`, mutex sleeps,
   `wait_for_completion`) are bounded by `LINUXDRM_UNBOUNDED_WAIT_MS`
   (10 s): quarantine plus unwind with `-ETIMEDOUT`. `schedule_timeout` ends
   when `jiffies` (HZ 1000 from the platform clock) has advanced by the
   timeout, as `kernel/time/timer.c`.
9. Interrupts are polled: the owner's step runs at every wait point; timers
   and work items run at wait points without a held lock and when the
   outermost operation leaves; `irq_work` runs as soon as the thread holds
   no lock (where `kernel/irq_work.c`'s self-interrupt would be taken: at
   once, or at the `spin_unlock_irqrestore` of the lock held while it was
   queued). RCU grace periods end with the outermost operation;
   `synchronize_rcu` runs the queued callbacks.
10. `capable()` is false for every client (`DRM_ROOT_ONLY` ioctls answer
    `-EACCES`, doc 4.2).
11. Registration replaced (`linuxdrm/device.c`): `drm_sysfs_minor_alloc`
    without the class, `drm_sysfs_init/destroy` empty, `device_add` marks
    the minor registered and names the bound device; files are opened as
    `drm_stub_open` does (the minor's driver `file_operations`).
12. Units not compiled, and what the core units call in them
    (`linuxdrm/excluded.c`): KMS ioctls (`drm_mode_*`, `drm_lease.c`,
    `drm_dumb_buffers.c`; decision D3, family lanes) answer `-EOPNOTSUPP`
    as for a driver without modeset (the vblank ioctls are `drm_vblank.c`'s
    own since round 3, item 26); `drm_prime.c` and `dma-buf.c` refused
    (no cross-process sharing); `drm_syncobj.c` as without
    `DRIVER_SYNCOBJ`; `drm_client.c` (fbdev emulation) and `drm_cache.c`
    (SSE4.1 copies) not used. Their per-file bookkeeping exists for the
    state in which none of their objects can be created.
13. The layer answers two core ioctls differently from upstream:
    `DRM_IOCTL_GEM_FLINK`/`GEM_OPEN` are refused (`-EOPNOTSUPP`, global
    names share buffers across processes) and `GET_CAP` reports 0 for
    `DRM_CAP_PRIME`, `DRM_CAP_SYNCOBJ` and `DRM_CAP_SYNCOBJ_TIMELINE`
    (refused features), `linuxdrm/device.c`.

## Host tests only

14. The KUnit suite runs on a `kunit/test.h` subset
    (`tests/host/linuxdrm/kunit/test.h`); `lib/test_xarray.c` and the dma-buf
    selftests run as `module_init` would run them, the latter with their
    own `st_filter` excluding the five subtests that race kernel threads
    (`dma_fence/race_signal_callback`, `dma_fence_chain/find_race`,
    `wait_forward`, `wait_backward`, `wait_random`): reported as not run.
    `kthread_run` refuses for any other caller; `prandom_u32_state` is
    `lib/random32.c`'s Tausworthe generator (test-only header).
15. Sanitizers: ASan with `-asan-globals-live-support=0` (the objects go
    through `ld -r` and objcopy); UBSan's `alignment` check is off for the
    upstream units only, as Linux builds them on x86
    (`lib/Kconfig.ubsan:122-130` defaults `UBSAN_ALIGNMENT` to
    `!HAVE_EFFICIENT_UNALIGNED_ACCESS`, selected by `arch/x86/Kconfig:210`);
    the idiom it reports is `list_for_each_entry` forming an entry pointer
    from an empty list's head (`drm_managed.c:69` on i386).

## Round 3 (TTM, DMA, AGP, IRQ/vblank, firmware; doc section 12)

Still no upstream byte changed: the 34 files added in round 3 (`drivers/gpu/drm/ttm/*`,
`drm_vblank.c`, `drm_vblank_work.c`, `include/drm/ttm/*`, `drm_vblank_work.h`,
`drm_framebuffer.h`, `drm_modeset_helper_vtables.h`, `drm_sysfs.h`, `drm_encoder.h`,
`drm_fourcc.h`, `uapi/drm/drm_fourcc.h`, `linux/firmware.h`) equal the archive members
(`SHA256SUMS`, checked by the host tier).

16. Configuration: `CONFIG_DRM_TTM`, `CONFIG_AGP` (so `ttm_agp_backend.c` is built, as
    `ttm-$(CONFIG_AGP)` in `drivers/gpu/drm/ttm/Makefile`) and `CONFIG_FW_LOADER` (the
    real `firmware.h` declarations, served by `linuxdrm/firmware.c`).
17. Glue headers: `drm_trace.h` (the three vblank tracepoints of
    `drivers/gpu/drm/drm_trace.h` as no-ops; the vendored tree has no such file, so
    `drm_vblank.c`'s `#include "drm_trace.h"` finds this one), `uapi/linux/sched/types.h`,
    `asm/agp.h` (`flush_agp_cache()` through the AGP seam, `map_page_into_agp` without an
    attribute change) and one-line `linux/` and `asm/` headers for `pgtable.h`, `pfn_t.h`,
    `mmzone.h`, `io-mapping.h`, `shrinker.h`, `swap.h`, `irq.h`, `set_memory.h`,
    `cacheflush.h`.
18. Build: `-Wno-unused-but-set-parameter` for the upstream units (`ttm_tt.c:250`).
19. Pages (`linuxdrm/mem.c`): every page belongs to a platform run of `2^order` pages with
    consecutive struct pages; no highmem (`kmap` is the linear address); the layer's pages
    are bounded by the owner's `ram_budget`; `si_meminfo` reports the platform's RAM (or
    twice the budget); `shmem_file_setup` still refuses, so TTM swap-out is refused and the
    budget bounds TT memory; shrinkers run through `linuxdrm_shrink`.
20. DMA: direct mapping (bus = physical), masks below 24 bits `-EIO`, a page above the
    mask refused (no swiotlb); `set_pages_array_*` through the platform or left
    write-back (recorded once); `vmap` of one linear run at its address, else the
    platform's `vmap`; `ioremap`/`memremap`/`io_mapping_*` only inside the owner's BARs.
21. `vmf_insert_pfn_prot`/`vmf_insert_pfn`/`vmf_insert_mixed` report to the mapping
    collector of a mapping request, `VM_FAULT_SIGBUS` outside one; `pgprot_writecombine`/
    `pgprot_noncached` set two caching bits above the VM flags.
22. Interrupts (`linuxdrm/irq.c`): `spin_lock_irq*`, `local_irq_*` and the rwlock `_irq`
    forms mask the interrupt callback through the platform; one action per device on the
    owner's line; a polled registration when no route is proven (Linux would fail
    `request_irq` on line 0, doc N9); threaded handlers' thread functions as work items;
    `disable_irq` keeps the handler out but does not mask the line at the controller;
    `free_irq` never fails (a refused platform detach is retried).
23. kthread workers (`drm_vblank_work.c`): queues run at the deferred points, never in a
    separate task (`sched_set_fifo` is a no-op).
24. Firmware (`linuxdrm/firmware.c`): only names the module declares, plain relative
    names, at most 16 MiB; no user-mode helper, sysfs fallback, cache or compressed
    variants; the data stay in the platform's copy.
25. AGP (`linuxdrm/agp.c`): user memory types only; the bridge seam writes the CPU caches
    back at every bind whatever `is_flushed` says (the pages stay write-back, doc N7).
26. `excluded.c`: until the KMS object core is compiled, `drm_crtc_from_index`,
    `drm_mode_object_find`, `drm_modeset_lock`/`unlock` (no acquire context),
    `drm_mode_copy` and `drm_lease_held` behave as the upstream functions do with an
    empty object registry and no lease; `drm_memcpy_from_wc` is `drm_cache.c`'s fallback
    path (no SSE in the kernel), except that its bounce tail copies the remaining bytes
    instead of a whole `MEMCPY_BOUNCE_SIZE` block (TTM's page copies never reach a tail).
27. `__ffs(0)`/`__fls(0)` are 0 instead of a compiler builtin's undefined value (x86
    `bsf`/`bsr` leave a value; `ttm_pool_alloc`'s loop step computes `__fls(0)`).

Recorded, not changed: `ttm_agp_backend.c:87-99` keeps `agp_be->mem` after unbinding a
bound object, and `ttm_agp_bind` returns 0 while `mem` is set (`:58-59`), so an object
moved TT -> SYSTEM -> TT is not bound into the GATT again (host test; doc N8).

Host tests only (round 3): `tests/host/linuxdrm/round3_driver.c` (test modules) and
`tests/host/linuxdrm_round3_test.c` (platform model). Linux v6.1 has no TTM KUnit tests
(`drivers/gpu/drm/ttm/tests` starts in v6.4), so these fixtures stand in.

## Round 4 (KMS object core, client mappings; doc section 13)

Still no upstream byte changed: the 89 files added in round 4 (the mode-setting units of
`drivers/gpu/drm/Makefile` `drm-y` and every unit of `drm_kms_helper-y` except
`drm_fb_helper.o`, which needs `CONFIG_DRM_FBDEV_EMULATION`; `drivers/video/hdmi.c`,
`lib/sort.c`, `lib/list_sort.c`, `lib/llist.c`, `drivers/i2c/algos/i2c-algo-bit.c`, and the
headers they include) equal the archive members (`SHA256SUMS`, checked by the host tier; every
one compared byte for byte with `linux-6.1.100.tar.xz` on 2026-11-25).

28. Configuration unchanged except what the new units need from the service header: no
    `CONFIG_DRM_FBDEV_EMULATION`, `CONFIG_FB`, `CONFIG_VGA_SWITCHEROO`, `CONFIG_DEBUG_FS`,
    `CONFIG_DYNAMIC_DEBUG_CORE`, `CONFIG_OF` (the display owner keeps the console, doc 4.8;
    the vendored headers' own stubs are used).
29. Build: `lib/sort.c` is compiled with `-DCIUKI_LDRM_NO_SWAP` (its wrapper struct has a
    member called `swap`, and the service header must not define Linux's `swap()` macro for
    it); `drm_atomic_uapi.c` gets `-include linux/compiler_types.h`, as Kbuild force-includes
    that header into every unit (`scripts/Makefile.lib` `c_flags`), because its first header
    `drm_atomic_uapi.h` uses `__must_check` before including anything.
30. Glue (`linuxdrm/kms.c`): `simple_strtoul`/`simple_strtol` (`lib/vsprintf.c`, video=
    strings), `kvasprintf`, `strscpy_pad`, `memchr_inv`, `memdup_user`; the i2c core subset
    the modules' DDC buses use (`i2c_add_adapter`, `i2c_add_numbered_adapter`,
    `i2c_del_adapter`, the bus lock operations, `__i2c_transfer`/`i2c_transfer` with
    `adapter->retries` and `adapter->timeout`, `drivers/i2c/i2c-core-base.c` semantics); no
    i2c client devices or drivers are instantiated (`drm_i2c_encoder_init` answers -ENODEV).
    This round-4 limitation is superseded for explicit GPU clients by the
    NVIDIA operational continuation below.
    `current_work()` reports the work item the deferred-work runner is executing
    (`drm_probe_helper.c` asks it inside its output-poll work).
31. `excluded.c`: the round-3 empty-registry stand-ins (item 26) and the KMS ioctl refusals
    (item 12) are gone (the units are compiled). New, for units still not compiled:
    `drm_sysfs.c` connectors have no sysfs node (`drm_sysfs_connector_add` 0, `kdev` NULL),
    its uevents (`drm_sysfs_hotplug_event`, `_connector_hotplug_event`,
    `_connector_status_event`) become the platform's `hotplug` hook;
    `drm_panel_orientation_quirks.c` (a DMI table of 2014+ tablets) answers
    `DRM_MODE_PANEL_ORIENTATION_UNKNOWN`, upstream's no-match result;
    `dma_buf_begin/end_cpu_access` refuse (only imported objects reach them; PRIME is
    refused).
32. Descriptors: the layer has no file-descriptor table, so the KMS paths that create one
    (sync files of `OUT_FENCE_PTR`, lease fds) fail at their first step with upstream's own
    error paths (`get_unused_fd_flags` < 0, `sync_file_create` NULL, `sync_file_get_fence`
    NULL); `DRM_IOCTL_MODE_CREATE_LEASE` is also refused by the OBJECTS policy.
33. The D3 mode policy (doc 13.2) is glue, not a change to the units: an OBJECTS device's
    `drm_mode_config_funcs`, `drm_crtc_funcs` and `drm_plane_funcs` are copied after the
    module's probe and their commit entry points (`atomic_commit`, `set_config`,
    `page_flip`, `page_flip_target`, `cursor_set`, `cursor_set2`, `cursor_move`,
    `gamma_set`, `update_plane`, `disable_plane`) replaced by refusals (-EACCES); the
    module's objects keep pointing at the copies until unbind.
34. Client mappings (`linuxdrm/map.c`, doc 13.1): `mmap` of the DRM file is emulated as
    `do_mmap`/`mmap_region` run it for a shared mapping (flags, page-rounded length,
    `vm_pgoff`, the driver's own `file_operations.mmap`), never with `VM_MAYEXEC`; the
    object's frames come from its own `vm_ops->fault`, a `VM_FAULT_RETRY` is retried once
    with `FAULT_FLAG_TRIED` as `mm/memory.c`'s callers do.

Host tests only (round 4): `tests/host/linuxdrm/round4_driver.c` (a TTM module whose objects
move between SYSTEM, TT and VRAM under client mappings), `round4_kms.c` (atomic and legacy
KMS modules with dumb buffers) and `tests/host/linuxdrm_kms_test.c`; the round-3 IRQ test
module now builds its CRTC with the KMS core (`drmm_mode_config_init`,
`drm_universal_plane_init`, `drm_crtc_init_with_planes`) instead of the stand-in.

## Round 5 (merge with fx-svga round 4; amendments; doc section 14)

35. **Listed change to upstream code** (lead decision N8):
    `drivers/gpu/drm/ttm/ttm_agp_backend.c` is compiled from a copy with
    `src/kernel/drivers/video/linuxdrm/patches/0001-ttm-agp-rebind-after-unbind.patch`
    applied (`linuxdrm/build.py` `PATCHES`, `--fuzz=0`). Upstream (v6.1.100,
    unchanged in mainline as of 2026-11-25: `raw.githubusercontent.com/torvalds/linux/master/drivers/gpu/drm/ttm/ttm_agp_backend.c`,
    whose only differences are `kmalloc_obj` and an `#include <linux/export.h>`)
    keeps the unbound `agp_memory` at `ttm_agp_unbind` of a bound object
    (`:87-99`) and returns 0 at once from `ttm_agp_bind` while it is set
    (`:58-59`): an object moved TT -> SYSTEM -> TT is not entered into the
    GATT again, and `ttm_agp_destroy` of a bound object only unbinds, leaking
    the `agp_memory`. The patch binds the kept `agp_memory` again (its page
    list refilled from the object's current pages, its type from the
    current caching) at the new place, and makes `ttm_agp_destroy` call
    `ttm_agp_unbind` a second time when the first one only unbound it.
36. `mm/dmapool.c` compiled unchanged (`linuxdrm/build.py` `MM_UNITS`); its
    infrastructure is glue: `struct device.dma_pools` (initialised by
    `device_initialize`, as `drivers/base/core.c:3152` does), device
    attributes accepted and never shown (no sysfs: `device_create_file`
    answers 0), `devres_alloc`/`devres_add`/`devres_free`/`devres_release`
    with `drivers/base/devres.c` semantics on the layer's managed actions
    (released at unbind, newest first), `want_init_on_alloc`/`_free` as
    with `CONFIG_INIT_ON_ALLOC_DEFAULT_ON`/`_FREE_` off. It replaces
    fx-svga's copy of the pool logic (vmwgfx overlay, its items 17/26).
37. `drivers/gpu/drm/drm_gem_ttm_helper.c` compiled unchanged
    (`TTM_HELPER_UNITS`, the same lines as fx-nv30 round 4's amendment 9),
    replacing the per-lane copies (fx-svga's in this tree; fx-r300's and
    fx-nv30's at their merges).
38. The PCI function vocabulary (`struct resource`, `struct pci_dev` with
    Linux's member names, `to_pci_dev` as `container_of`,
    `pci_resource_start/end/flags/len`) is the layer's (one definition;
    the vmwgfx overlay's is gone). `agp_copy_info` fills
    `agp_kern_info.device` with the host bridge the platform's seam reports
    (vendor, device, class `PCI_CLASS_BRIDGE_HOST`; no subsystem ids), as
    `drivers/char/agp/backend.c` sets `bridge->dev` (fx-r300 D17).
39. fx-nv30 round 4 amendments 11, 13 and 14 adopted unchanged (the same
    hunks as `wt/nv30` 912b43fbd): `linuxdrm_bind` accepts a module whose
    probe registers its own `drm_device`; a wait step under only sleeping
    locks (mutex, ww_mutex; `mutex_trylock` records its lock as sleeping)
    runs deferred work, a held spinlock or RCU section still blocks it;
    `__ffs64(0)` is total; `shmem_file_setup` gives a GEM object a backing
    file that never holds a page.
40. The verifier sync service `linuxdrm_vsync` (fx-nv30 amendments 6/10,
    decision D5) is glue: `dma_fence_wait_timeout` of the prefix's fence,
    then `engines_idle` polled at the layer's wait steps within the same
    bound; an expired bound is the layer's hung wait (`ldrm_hang`).
41. OBJECTS guard: a module whose `drm_mode_config_funcs` has no
    `fb_create` (vmwgfx's mode configuration without its KMS unit) gets a
    refusal (`ERR_PTR(-EOPNOTSUPP)`) in the guard's copy, where Linux would
    call NULL (every Linux KMS driver sets it).
42. `include/linux/{dmapool,stat}.h` one-line glue headers; `struct
    device_driver` gains `pm` (vmwgfx's `dev_pm_ops`).

Host tests only (round 5): `tests/host/linuxdrm/round3_driver.c` (AGP rebind
and destroy while bound, `agp_kern_info.device`, a TTM kernel object,
`linuxdrm_vsync` on the IRQ module's fences), `tests/host/linuxdrm_round3_test.c`
(modes `vsyncstuck`, `vsyncbusy`), `tests/host/linuxdrm_kernel_test.c` (the
unified kernel platform), `tests/host/vmwgfx_owner_test.c` (client mapping
hooks through the adapter).

## fx-r300 Round 9 layer amendments (2026-11-26)

CiukiOS glue only; all 225 upstream hashes unchanged. `linuxdrm_owner`
appends `step`/`step_ctx`; wait progress uses that device's callback before
the legacy platform fallback. The adapter requests render nodes, with
primary fallback for drivers without DRIVER_RENDER. Queued IRQ thread
work checks disabled/freed/quarantined/owner-lost state before entering a
module. The kernel AGP seam reports x86's cant_use_aperture=0; `agp.c`
admits only an acquired bridge's aperture and `mem.c` uses the platform
ioremap/iounmap for it, rejecting cached requests and ranges crossing its
end. No upstream file or interrupt-line masking policy changed. Full
threaded Radeon line delivery still needs the shared kernel service.


## NVIDIA operational continuation: explicit I2C clients

The shared `kms.c` service now implements the device/driver lifetime requested
in gpu-platform-complete.md section 23. Original registered probes, managed
actions, ID matches and removals execute; refusals retain an unbound device.
Last put owns client storage. Adapter deletion retires its clients, driver
removal permits rebind, and active/retained pointers are scanned by the
existing module-unload proof. The two Linux personalities stay separate.
No vendor I2C or chip programming algorithm is recreated.

`patches/0002-encoder-init-unwind.patch` applies with zero fuzz to a derived
copy of `drm_encoder_slave.c`: a failed initializer clears the encoder's
slave fields before the client is freed. The upstream path otherwise leaves
`bus_priv` dangling. CH7006's matching error guards are listed by the
nouveau donor. The complete original CH7006/SiI164 modules are linked there;
all source hashes in this archive remain unchanged.

## fx-intelops Round 3 continuation: implicit file mappings

No upstream source changes. The shared `shmem.c` resident file has real
file mmap and pagecache-fault operations (Linux 6.1.100 `mm/shmem.c`
shmem_fault/shmem_mmap semantics). `map.c` shares VMA setup with explicit
GEM offsets; `device.c` exposes `linuxdrm_ioctl_mapped` only with a complete
caller VM transport. `port.c/port.h` save/restore that transport across
entry frames and route address-space revocations to its copied VMA
callbacks. Unmap release refusal keeps the mapping and file reference;
successful removal unlinks before the final file put. The ordinary
process ioctl still has no implicit kernel mapping capability. Private
declarations are in `linuxdrm.h` and `ciuki_linuxdrm.h`; no SDK/syscall ABI
changes. `i915_port_test.c:native-mmap` tests the unchanged i915 GEM_MMAP
handler with real shared aliases and WB/WC page faults, revocation,
refault, handle-close lifetime and release failure/retry. Production
kernel DDX VM/file composition remains to be wired.
Before a native file fault changes a resident page's type from WB, the
collector revokes its earlier file aliases; refault reports the applied
type. The same-page WB/WC test covers this ordering. The optional
`test_i915_port.py --native-bufmgr` gate compiles the five unchanged
libdrm-intel 2.4.33 units and exercises their CPU map/reloc/exec/lifetime
caller on this service. It does not replace the missing production
native mapping callbacks. See the continuation in `intel-ddx-port.md`
and the Linux 6.1 PAT driver API cited there.

## fx-intelops native primary/file transport

Platform glue only, no new upstream patch: `linuxdrm/native_ddx.c/.h`
borrows the existing provider and original primary/display files. It
transports original master/magic authentication, ioctls, complete event
reads and poll; copied VM callbacks give each CPU/GTT VMA a distinct
retained lease. `map.c:linuxdrm_map_mapped` reuses the same alias/lifetime
operation as implicit vm_mmap. `xddx/drm.c` reserves bookkeeping before an
ioctl can create an alias and retains it on later error, without retry.
Explicit mappings preserve 64-bit DRM byte offsets on i686 until the
existing layer validates their page offsets.
Owner operation-completion errors propagate through the transport;
consumed file/VMA cleanup tokens survive for a retry without double release.
Binding contexts have monotonic identities too, so old services cannot
open a later owner binding that reused the same storage.
The kernel build links the native transport outside the Linux library.
All upstream hashes remain unchanged. See the latest continuation in
`docs/design/intel-ddx-port.md` for source lines and evidence boundaries.

## fx-intelops complete DMI driver services (Linux 6.1.100)

The pristine `drivers/firmware/dmi_scan.c` and reference copies of
`include/linux/dmi.h` and `include/linux/mod_devicetable.h` come from the
exact `gregkh/linux` tag `v6.1.100`. `UPSTREAM.json` records their original
Git blob identities and SHA256SUMS covers their untouched bytes. They
remain GPL-2.0 licensed. `linuxdrm/dmi_generate.py` checks those hashes and
produces the deterministic `ciuki/dmi_scan.inc` and `dmi_records.h` views.

The view keeps the complete BIOS scan, SMBIOS2/3/legacy entry validation,
record decoder, all identification fields, OEM/onboard/slot/IPMI and DIMM
catalogues, matching/callback functions, date/vendor/serial and walk APIs.
Only sysfs table-file publication (`raw_table_read` through `dmi_init`) is
outside the native display personality. EFI discovery is not selected by
the BIOS boot contract; the original non-EFI scan path is selected. There
is no substituted parser or per-card quirk algorithm. Changes to the view:

1. Replace Linux includes with the existing shared service declarations;
   retain exact DMI records and public Linux function declarations.
2. Before advancing a formatted record, bound its length by the remaining
   table. Stop before advancing past a missing double-NUL terminator.
3. `dmi_save_release` requires the indexed minor byte to exist (`<=`, not
   `<`). OEM string allocation failure must not create a NULL device name.
4. Read the original potentially unaligned device/slot u16 fields with
   the packed unaligned service, retaining all original field offsets.
5. Route printk's `%pUl`/`%pUb` UUID conversion to deterministic native
   formatting with Linux's original byte order; keep the version choice.
6. Make the DIMM save index binding-owned and resettable with the snapshot.
7. Bound invalid DMI field/slot indexes; preserve NULL/equality semantics.
8. Reject a SMBIOS3 physical address unrepresentable by this non-PAE
   kernel before conversion to `phys_addr_t`; the scanner may then find
   its original 32-bit fallback.

`linuxdrm/dmi.c` supplies the firmware-copy and tracked allocation services.
Snapshot OOM refuses driver probe; a failed probe, normal removal and
quarantine retain/release it with the module's actual lifetime. Native
firmware copying uses existing direct PTEs or a reserved read-only firmware
mapping, revoked on return. No sysfs/EFI/GPU operation reports a fabricated
success. The layer exports these Linux names through its existing
`linuxdrm__` namespace. The original source view has its raw strong symbols
checked against the other library and module objects by the Intel gates.

The full bind allocation sweep also exposes a pristine `drm_drv.c`
managed-release bug: `drm_minor_alloc` registers `drm_minor_alloc_release`,
then stores `drm_sysfs_minor_alloc`'s error pointer in `minor->kdev`.
Its registered cleanup calls `put_device` on that failed value. Listed
patch `0002-drm-minor-failed-device.patch` saves the errno and clears
`minor->kdev` before returning, so cleanup releases only real devices.
The original file remains pristine; `build.py` applies the single hunk.
Every allocation ordinal in a real bind is covered with retry/accounting.

## fx-intelops native supervisor BO VM

No upstream source byte, compilation view, source list or hash changes.
`native_vm_kernel.c/.h` is shared platform glue outside this Linux library:
lazy VMM alias reservation, the existing map_pages CPU/GTT fault service,
synchronous revocation, checked CPU-only release and a guarded native
callback on the retained device. The library's new linuxdrm_execute entry
uses the existing ldrm_frame; native fault containment uses its existing
quarantine/unwind and preserves the innermost ioctl's bookkeeping.
An error removes every native PTE of that owner while retaining GEM/file
references. Task/IRQ scope checks prevent borrowing a caller's authority.
Active callbacks retain their native owner through the completion hook,
so checked fini refuses even when no file has been opened yet.
The VMM shares its existing vmap arena and ioremap memory-type selection;
no driver register, firmware mailbox or command algorithm is added here.
See docs/design/intel-ddx-port.md for primary sources and host boundaries.


## Native BO-library invariant transport (fx-intelops continuation)

No Linux source/pin change. The shared native primary-file operations now
lend a fatal-library callback to the same retained execution scope as the
native BO mapper. Upstream process-fatal invariants and unchecked realloc
failure unwind that scope and retain/quarantine the display device rather
than returning to the failed operation or panicking. The common execution
fault diagnostic now names a native display callback, covering both BO
invariants and validated alias faults. The original Linux frame/quarantine
algorithm and all file/VMA references remain unchanged. Caller, complete
library/source records and model evidence are in the Intel DDX contract.

## fx-intelops final round (2026-12-19): ACPI services for the display modules

No upstream file of this tree changes. The layer glue gains
`linuxdrm/acpi.c`, one shared copy of the ACPI services a v6.1.100 display
module reaches with `CONFIG_ACPI` (first user: i915's
`display/intel_opregion.c`), each written from the cited upstream source:

- `drivers/acpi/event.c` 25-50 (`register_acpi_notifier`,
  `unregister_acpi_notifier`, `acpi_notifier_call_chain`) on
  `kernel/notifier.c` 22-94 (`notifier_chain_register`: priority order,
  -EEXIST with a WARN for a block already registered;
  `notifier_chain_unregister`: -ENOENT; `notifier_call_chain`: stops at
  `NOTIFY_STOP_MASK`). The kernel's ACPI video worker
  (`src/kernel/acpi/video.c`) hands each notification of the video bus or of
  an output to the seam `linuxdrm_acpi_event` with Linux's
  `acpi_bus_event` fields (class "video", the 4-character ACPI name, the
  notify value, data 0), as `acpi_video_bus_notify`/`acpi_video_device_notify`
  call `acpi_notifier_call_chain` (drivers/acpi/acpi_video.c 1588, 1629,
  1662). Linux runs the chain on the kacpi_notify workqueue; the layer
  queues the event (16 entries, single producer, single consumer, no lock)
  and runs the chain in the owner's context at its next deferred-work point
  with no lock held (`port.c run_deferred`). A full queue drops the event
  with -ENOSPC; the chain's answer does not reach the producer (Linux's
  acpi_video uses NOTIFY_BAD only to suppress its own key event, and the
  kernel's ACPI video sends no key events).
- `drivers/acpi/video_detect.c` 814-874 `__acpi_video_get_backlight_type`
  (6.1.100 stable): the kernel parameter, the DMI quirk table,
  nvidia-wmi-ec and apple-gmux do not exist in CiukiOS, so the answer is the
  autodetection branch: ACPI video when the firmware has a backlight-capable
  video output (`_BCL`/`_BCM`, platform `acpi_video` fact) unless a native
  driver asked and the firmware answers Windows 8 `_OSI`
  (`prefer_native_over_acpi_video`), native once a native driver asked,
  vendor otherwise.
- `kernel/iomem.c` 71-160 `memremap`/`memunmap`, upstream's order (WB,
  then WT, then WC): MEMREMAP_WB outside the owner's BARs and aperture is
  firmware memory mapped through the new optional platform callback
  `firmware_map` (8 live mappings per binding); inside them, WB alone is the
  owner's cached ioremap (the behaviour of the former macro), and WB with
  other types (TTM's `ttm_cached` I/O: WB | WT | WC) goes straight to WT
  (uncached) and WC, since the platform never maps device memory
  write-back, where upstream's chain also ends when `arch_memremap_wb`
  cannot map. What a module leaves mapped or registered is given back at
  the unbind, with a record, and events still queued are dropped.

The kernel platform (`linuxdrm/kernel.c`) maps firmware memory only when
every page lies in one E820 reserved, ACPI or NVS entry (never RAM), below
4 GiB and at most 1 MiB, write-back after `vmm_cache_alias_ok`; the mapping
window stays for the boot (the kernel's MMIO window allocator does not free).
Host evidence: `tests/host/linuxdrm/acpi_test.c` (test_linuxdrm.py),
`tests/host/linuxdrm_kernel_test.c` (firmware memremap) and the i915
`display-opregion` scenario.

## fx-intelops round 2 (2026-12-19): ACPI device nodes and the backlight class

No upstream file of this tree changes.

ACPI device nodes (lead item 5). `drivers/acpi/video_detect.c` (v6.1.100)
is now compiled whole from `third_party/linux-acpi-6.1.100` (its notice,
licence and hashes there) instead of being restated: its command-line
parsing (empty `acpi_video_backlight_string`, no kernel command line), its
DMI quirk table (through the layer's DMI services), the nvidia-wmi-ec and
apple-gmux checks, the `find_video` walk and `__acpi_video_get_backlight_type`
814-874. `linuxdrm/acpi.c` serves what it and the modules' ACPI code call
(`include/ciuki_linuxdrm_acpi.h`, `acpi_include/linux/{acpi,pci,pnp,backlight}.h`)
over the kernel's ACPI device nodes (platform `acpi_nodes`/`acpi_node`/
`acpi_wmi`/`acpi_evaluate`/`pci_function`, `src/kernel/include/ciuki/acpi_nodes.h`):
`acpi_walk_namespace` (drivers/acpi/acpica/nswalk.c order), `acpi_fetch_acpi_dev`,
`acpi_match_device_ids`, `acpi_has_method`, `acpi_is_video_device` and
`acpi_backlight_cap_match` (drivers/acpi/scan.c), PCI companions with
`find_child_checks` scoring (drivers/acpi/glue.c), `acpi_get_pci_dev`,
`pci_get_device` (drivers/pci/search.c), `acpi_evaluate_object`,
`acpi_evaluate_dsm`, `acpi_check_dsm` (drivers/acpi/utils.c 742-768) and
`wmi_evaluate_method`, the results relocated from the kernel's answer. The
former platform bit "an output with _BCL and _BCM" is gone. The kernel
platform waits for the node inventory, bounded at 15000 ms, before the first
probe (`linuxdrm/kernel.c ldk_acpi_settle`, lead decision 4c).

Backlight class (lead decision 4a, addendum 2). `linuxdrm/backlight.c` with
the opt-in header `include/ciuki_linuxdrm_backlight.h` is one shared copy of
`drivers/video/backlight/backlight.c` (v6.1.100, blob
b788ff3d0f45ea0c1cd751a01b83762ad53a69d0) for every display module:
`include/linux/backlight.h` 23-461 (enums, `backlight_ops`,
`backlight_properties`, `struct backlight_device`, `backlight_update_status`,
`bl_get_data`, the FB_BLANK helpers when the module has `<linux/fb.h>`),
`backlight_device_register` 405-462 (props copied, an invalid type made
`BACKLIGHT_RAW` with a WARN, `BACKLIGHT_REGISTERED` notified),
`backlight_device_unregister` 520-549, `backlight_device_set_brightness`
230-251 (`-EINVAL` past `max_brightness`), `backlight_force_update` 384-402,
`backlight_device_get_by_name` (a reference) and `_by_type`,
`backlight_register_notifier`/`_unregister_notifier` 574-595 and
`actual_brightness_show` 288-305 for the value read back. The layer's
names carry the `ldrm_` prefix behind the header's macros, so a module that
still defines Linux's names (radeon's `excluded.c`) links unchanged. Its
CiukiOS side: the oldest registered device of the bound module is published
to the kernel through the optional platform callbacks `backlight_publish`,
`backlight_report` and `backlight_withdraw` (the kernel's NATIVE method,
`core/backlight.c`); `linuxdrm_backlight_request` (a seam, any context)
queues one value (a newer one replaces it, counted), applied by
`backlight_device_set_brightness` at the owner's next deferred-work point
with no layer lock held (`port.c run_deferred`, as sysfs writes run in
process context), and reported back with the device's value; a quarantined
or lost binding answers `-EIO`; the unbind withdraws the device and
publishes the next one; what a module left registered is unlinked at the
unbind with a record. Host evidence: `tests/host/linuxdrm/backlight_test.c`
(test_linuxdrm.py), `tests/host/linuxdrm_kernel_test.c` (the NATIVE method)
and the i915 `display-opregion` scenarios.

## fx-intelops round 3 (2026-12-19): the backlight class is a CiukiOS layer; brightness precedence

Lead decisions on round 2. The backlight class above is platform glue, not
an upstream copy: `linuxdrm/backlight.c` and
`include/ciuki_linuxdrm_backlight.h` restate
`drivers/video/backlight/backlight.c` and `include/linux/backlight.h`
(v6.1.100) without sysfs and with `ldrm_` names. No byte of them is listed in
`UPSTREAM.json` `files` (its `intelops_round3_backlight_class` entry says so);
where this file's addendum-2 text calls the class "one shared copy", read
"one shared restatement". No upstream hunk.

Brightness precedence follows `__acpi_video_get_backlight_type`
(`drivers/acpi/video_detect.c` 814-874) exactly, replacing addendum 2's
"NATIVE is the third method": with no command line, DMI quirk, nvidia-wmi-ec
or Apple gmux on these machines, ACPI video wins when the firmware has a
brightness output unless a native device exists and
`prefer_native_over_acpi_video` holds (`acpi_osi_is_win8`; no ChromeOS EC);
then native; then the vendor method (thinkpad_acpi's `brightness_init`
registers only for `acpi_backlight_vendor`). The kernel's method service
applies that order whichever registers first (`src/kernel/core/backlight.c`
`prefers`, Windows 8 `_OSI` from `acpi/video.c fw_video_caps`): on firmware
without ACPI brightness control the NATIVE device replaces the ThinkPad
NVRAM level, and a ThinkPad registration is refused while NATIVE is
registered, so call 73 (the Control Panel slider) drives `intel_backlight` on
855GM ThinkPads. Host evidence: `tests/host/backlight_test.c` `test_native`.
## fx-chromeh6 part 3: PCI bus ID (2026-12-21)

`drivers/gpu/drm/drm_pci.c` is added byte-identical (`UPSTREAM.json`
`chromeh6_pci_busid`; streamed from the archive, whose SHA-256 equals
`archive_sha256`) and compiled as Linux's `drm-$(CONFIG_PCI) += drm_pci.o`
(Makefile line 30); the configuration already set `CONFIG_PCI`.
`CONFIG_DRM_LEGACY` stays off, so only `drm_get_pci_domain` and
`drm_pci_set_busid` are built. Glue only, no upstream byte changed:

1. `ciuki_linuxdrm.h`: `dev_is_pci(d)` was the constant `false`; it is now
   Linux's `((d)->bus == &pci_bus_type)` (`include/linux/pci.h`), with a
   one-member `struct bus_type` and a trailing `bus` member in the glue's
   `struct device`. For `drm_pci.c` alone (`-DCIUKI_LDRM_PCI_UNIT`) it adds
   `PCI_SLOT`, `PCI_FUNC` and `pci_domain_nr` (x86 `CONFIG_PCI_DOMAINS`
   answers the root bus's segment, 0 on every CiukiOS target).
2. `device.c` defines `pci_bus_type` (`drivers/pci/pci-driver.c`).
3. A module glue that presents its owner's function the way the PCI core
   does (`drivers/pci/probe.c` `pci_setup_device`:
   `dev->dev.bus = &pci_bus_type`) gets `drm_set_busid`'s
   `drm_pci_set_busid` answer `pci:DDDD:BB:SS.F` for `DRM_IOCTL_GET_UNIQUE`
   after `DRM_IOCTL_SET_VERSION` 1.1 or later (domain 0 below interface
   1.4), as on Linux. The Chrome9 glue does this (libdrm `drmOpenByBusid`
   and xf86-video-modesetting's `probe_hw_pci` read that answer). Every
   other module leaves `dev.bus` NULL and keeps its `dev->unique` answer,
   which is its previous behavior.

## fx-h6land (2026-12-22): one resident shmem service for every module

No upstream file of this tree changes. fx-chromeh6 part 2 and fx-intelops
round 3 each gave the shmem backing files a page cache (chromeh6 in
`port.c`, for the GEM shmem helper of the Chrome9 module; intelops in
`linuxdrm/shmem.c`, for i915). The integration keeps one: `shmem.c`, which
already serves `drm_gem_get_pages` (`shmem_read_mapping_page` with the
cache's reference plus the reader's, `put_page`/`pagevec_release`),
`shmem_truncate_range` (PTEs revoked first, partial pages zeroed) and the
last `fput`. chromeh6's copy, whose page flags would have overlapped
`LDRM_PAGE_DIRTY`/`LDRM_PAGE_ACCESSED`, is not kept. What only chromeh6 had
moves into `shmem.c`:

- `invalidate_mapping_pages` (`mm/truncate.c`, v6.1.100 lines 563-568, via
  `invalidate_mapping_pagevec` 501-547 and `mapping_evict_folio` 269-282):
  a cached page leaves the cache only when it is clean (no
  `LDRM_PAGE_DIRTY`), unused (the cache's reference only) and unmapped.
  The layer keeps no per-page mapcount, so "unmapped" means no VMA of the
  file covers the page (`map.c` `ldrm_file_range_mapped`); a covering VMA
  keeps the page whether or not its PTE was faulted in. The one caller,
  the 6.1.100 GEM shmem helper's `drm_gem_shmem_purge_locked`
  (`drm_gem_shmem_helper.c` 483-485), calls it after emptying the file
  with `shmem_truncate_range`, so it finds nothing and answers 0, as the
  chromeh6 version did. chromeh6's version answered 0 for every call
  ("a shmem page is never clean"), which the shared service's pages,
  clean until something dirties them, do not satisfy.

Host evidence: `tests/host/linuxdrm/round3_driver.c` `ciuki_r3_shmem`
(`test_linuxdrm.py`, with its allocation-failure sweep) now also checks
that only a clean, unreferenced page leaves the cache, that a dirty page
and the held pages stay, that an empty range or a NULL mapping drops
nothing, and that the dropped index reads back as a fresh zero page.

fx-h6vma: `tests/host/i915_port_test.c` scenario `native-mmap` (helper
`tests/host/i915_port_linux.c`) checks the mapped half on live GEM_MMAP
aliases of the shmem file: with pages 1-2 clean and unpinned, the call over
[1,2] answers 0 while an alias covers both, and 1 (page 1 kept) when only a
page-1 alias is left; with `ldrm_file_range_mapped` forced false the
scenario fails.

Known limit (dirty bit at unmap). Linux's `zap_pte_range`
(`mm/memory.c` v6.1.100 lines 1444-1447) marks a file page dirty from a
dirty PTE at unmap. The layer's `linuxdrm_unmap` (`map.c`) does not redirty,
and `resident_fault` dirties only at fault time (`shmem.c`). A page cleaned
while a writable alias maps it, written through the alias, then unmapped,
would be clean in the layer and `invalidate_mapping_pages` would drop it,
where Linux keeps it. No caller can reach this today: the only path that
cleans shmem pages is i915 `__shmem_writeback`, which redirties through
`resident_writepage`, and the only caller of `invalidate_mapping_pages`,
`drm_gem_shmem_purge_locked`, runs after `shmem_truncate_range`. Revisit it
if a caller cleans shmem pages without `writepage` or invalidates without
truncating; the fix is to redirty a writable alias's covered pages in
`linuxdrm_unmap`, as `zap_pte_range` does.
