# Changes to Linux v6.1.100 for the shared DRM layer

**No upstream byte is changed**: every file of this directory equals the
member of the same path in `linux-6.1.100.tar.xz` (`UPSTREAM.json`; the host
tier `tests/host/test_linuxdrm.py` checks `SHA256SUMS`). The adaptations
below live outside these files, in `src/kernel/drivers/video/linuxdrm/`
(CiukiOS platform glue, GPL-2.0-only) and in the build.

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
    as for a driver without modeset; vblank ioctls (`drm_vblank.c`, round 3)
    as for a device without vblank; `drm_prime.c` and `dma-buf.c` refused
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
