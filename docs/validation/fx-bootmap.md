# Early network workspace allocation

Research and implementation decision for `fx-bootmap`:

- Upstream [lwIP 2.2.1 `mem.c`, heap geometry and `mem_init()`](https://github.com/lwip-tcpip/lwip/blob/STABLE-2_2_1_RELEASE/src/core/mem.c#L330-L344)
  explicitly supports `LWIP_RAM_HEAP_POINTER`. The backing must include the
  aligned `MEM_SIZE`, two aligned allocator records and alignment slack, and
  must exist before `tcpip_init()` calls `lwip_init()`/`mem_init()`.
- Upstream [lwIP 2.2.1 `tcpip_init()`](https://github.com/lwip-tcpip/lwip/blob/STABLE-2_2_1_RELEASE/src/api/tcpip.c)
  initializes the heap synchronously before starting the core thread. Allocate
  and publish the workspace first; allocation failure must not enter lwIP.
- Windows 98 Resource Kit, chapter 28, “The Virtualization Driver”, local
  read-only `build/rskt/wrkc28_3.htm`, describes loading driver resources when
  needed and distinguishes loaded resources from page-locked memory. This
  change uses permanent resident backing after admission; it introduces no
  paging or claim of undocumented Windows behavior.

Repository checks: `kheap.c` accepts at most 2040 bytes, so these workspaces
cannot use `kmalloc()`. `pmm_alloc_normal_run()` is the existing permanent
workspace allocator and never falls back to the scarce ISA DMA zone.
`net_stack_init()` already reserves the total 1024-page network commitment;
allocated workspace pages must be charged to `MM_NET` within that promise.

Decision: allocate one page-aligned workspace containing the unchanged 1 MiB
lwIP heap (257 pages including its existing 1028 KiB bucket) and eight
unchanged 32 KiB syscall buffers (64 pages). Allocate once before lwIP starts,
zero before publication and keep it for the network lifetime. Admission or
allocation failure returns `-ENOMEM`; pre-start failure restores the static
page ownership and network commitment. No buffer limits, boot-map guard,
2 MiB reserve, console history or timing stall capacity change. Keep runtime
pages in the host 4 MiB proof rather than treating removed BSS as savings in
total network RAM. Standalone host users of upstream `mem_init()` must prepare
the same backing explicitly.

Host evidence: the affected production i686 objects have 1,313,320 bytes of
BSS before and 2,576 after, with no data in either set: 1,310,744 bytes freed.
Code/read-only data grows by 225 bytes. The network proof includes all 321
runtime pages and totals 3,551,232 bytes, below 4,194,304. Both 95-TU target
compile checks and the five boot-map guard tests pass. The real-stack and
workspace assertions pass, but sanitizer processes cannot finish leak checks
under the sandbox's ptrace restriction; those runs are not green evidence.

The directive-provided baseline is `__kernel_end=0xc0cfd000`, with 2,072,576
bytes of headroom. The final after ELF symbol/headroom must be measured by
the lead's canonical build; no image is built in this worktree. Exact commands,
remaining failures and source links are in `build/codex/fx-bootmap-report.md`.

## Round of 2026-11-22: per-device driver state and resident buffers

The integration tree `cc56dc839` stopped at the boot-map guard of
`scripts/build_kernel.py` (`__kernel_end=0xc0cf9000`, physical end
`0x00cf9000`, headroom 2,088,960 bytes for 2,097,152 required). The image
holds `.data` 123,080 bytes and `.bss` 4,255,744 bytes; 78 static objects of
16 KiB or more (`llvm-nm --size-sort -S`) total about 3.4 MB. The directive
asks for structural room: at least 1 MiB more headroom (3 MiB or more),
without changing `BOOT_MAP_LIMIT`, the required headroom or the guard.

### Sources and decisions

- Linux driver model: private device state is allocated in `probe()` when a
  device is bound and released when it is unbound or when `probe()` fails
  ([driver-api/driver-model/driver](https://www.kernel.org/doc/html/latest/driver-api/driver-model/driver.html));
  managed allocations (`devm_kzalloc`) are released on probe failure and on
  detach ([driver-api/driver-model/devres](https://www.kernel.org/doc/html/latest/driver-api/driver-model/devres.html)).
  CiukiOS's display registry (`drivers/video/registry.c`) calls the family
  callbacks only on the one *bound* driver; `probe()` there is a repeated
  predicate and the bind is `eligible`/`attempt_begin`/`start`. So a 2D
  family takes its engine record at that bind (`engine_bind`) and keeps it
  while bound (a refused start keeps its reason for `summary`, as the
  X server keeps `ScrnInfoRec` until `CloseScreen`, lowmem2). A 3D owner takes
  its device record at its first qualification, the 3D probe, and keeps it
  for the boot: a refused or lost qualification is evidence that
  `owner_stop`, `owner_attach` and the Mesa entries still consult (the host
  fixtures assert `lost`/`contained` after a charged failure). A display
  adapter is never unbound in CiukiOS, so no remove path exists.
- Allocation: `<ciuki/kpages.h>` (lowmem2) takes a zeroed
  `pmm_alloc_normal_run()` run in the kernel's linear map; it never takes ISA
  DMA memory. New `kpages_alloc_owner`/`kpages_free_owner` charge another
  ledger owner: the objects that lived in the image's net BSS region
  (`__net_start..__net_end`, moved to `MM_NET` by `net_stack_init` and
  counted against the 1024-page network promise) are charged to `MM_NET`, so
  the network accounting is unchanged. Hosted fixtures keep `calloc`.
- Initialized per-device tables leave `.data`: the i810 and i740 engines are
  seeded from a `const struct video_native` template (a few hundred bytes of
  `.rodata`); the rest of the record is the zeroed run, as the static was.
- Every transient kernel `struct vfs_table` (about 20 KiB each) now uses
  `fs/vfs_table_pages.h` (lowmem2), opened and closed with each use; the
  long-lived boot-log table and its 32 KiB write batch are taken at
  activation and kept. An allocation failure is the existing `-FS_ENOMEM`
  storage error of each caller.
- lwIP memory pools stay static. Upstream 2.2.1 declares each pool with
  `LWIP_DECLARE_MEMORY_ALIGNED` and stores its address in a `const struct
  memp_desc` initializer (`src/include/lwip/memp.h`, `LWIP_MEMPOOL_DECLARE`),
  so the base must be a link-time address; the only upstream alternative,
  `MEMP_MEM_MALLOC=1`, serves *all* pools from the heap and upstream warns
  about speed and interrupt use (`src/include/lwip/opt.h`). Pool sizes and
  allocation behaviour stay identical.
- Windows 98 Resource Kit, chapter 28 (`build/rskt/wrkc28_3.htm`, "The
  Virtualization Driver"), loads driver resources when the device needs them;
  it imposes nothing on the boot map, which is CiukiOS's own constraint.

### What moved

| Object (unit) | Bytes | Now |
| --- | ---: | --- |
| 25 `struct vfs_table` (audio_dev, registry_master, bootlog, system_settings, hardware_check_storage, selftest_checks ×2, joystick_storage ×2, net/settings, bridge_runtime, native_activation, dosvm_disk, dosvm_selftest, probes, fat_probes, f2_probes_files, f3_probes_titles, f3_probes_dos_conformance, f4_probes_media ×3, selftest, installer_probe, f5_restart_observer) | 515,500 | run per use (bootlog: at activation, kept) |
| i810 3D `device` (i8103d_owner.c) | 86,292 | first qualification |
| i810 2D `engine` (i810/driver.c, `.data`) | 70,252 | bind, const template |
| i740 `engine` (i740/driver.c, `.data`) | 4,544 | bind, const template |
| Mach64 3D `device` | 64,100 | first qualification |
| UniChrome 3D `device` | 41,336 | first qualification |
| VMware SVGA3D `device` | 8,496 | first qualification |
| Savage 3D `device` + `probe_costs` | 64,648 | one run at the bound card's first record hook |
| AGP port `devices` + `buses` (agp/linux_port.c) | 13,568 | first PCI scan, platform `storage` hook (agpgart.c) |
| NIC `devices` (drivers/net.c) | 52,864 | per device at attach/registration, `MM_NET` |
| socket `requests` (net/lwip/sockets.c) | 263,168 | `cu_sockets_init`, `MM_NET` |
| NIC hand-off `outgoing` (net/lwip_handoff.c) | 49,048 | `net_stack_driver_start`, `MM_NET` |
| lwIP mailbox pool `mboxes` (net/lwip/sys_arch.c) | 43,456 | `cu_workspace_init` (`cu_arch_init`), `MM_NET` |
| PPP `link` (net/lwip/ppp_port.c) | 16,796 | `net_ppp_init`, `MM_NET` |
| DOS VM `networks` (vm/dosvm_network.c) | 86,616 | first attach, `MM_NET` |
| signal thread sidecars (proc/signal.c) | 104,448 | `proc_init` (`proc_signal_init`) |
| black-box `replay` (core/blackbox.c) | 65,537 | system-volume bind |
| bootlog write `batch` | 32,768 | activation |
| device query `query_buffer` (core/devices.c) | 38,572 | first query (syscall) |
| ACPI inventory `records` | 36,352 | first record (`fw_inventory_storage`, acpi/platform.c) |
| self-test `optical_buffer`, report `log_text` | 65,536 | the check / the self-test boot |
| settings `text` (system_settings.c) | 24,576 | `system_settings_load` only |
| FAT cache probe `cache_fixture` | 32,948 | first cache probe |

Allocation failures follow each subsystem's existing paths: a refused driver
bind reports `driver_memory` and stays on the CPU/software path; a refused
3D qualification logs `reason=device_memory` and keeps 3D off; network
objects make `net_stack_init` return `-ENOMEM` ("stack_no_memory"); a NIC
record refusal stops the scan; the signal table panics in `proc_init` like
the PID 1 task that follows it; the black-box replay is skipped (records
still go to serial); the self-test report keeps its serial records.

### What stays, with the reason

| Object | Bytes | Reason |
| --- | ---: | --- |
| console `hist` (core/console.c) | 247,296 | klog history from the first line (before `pmm_init`), panic repaint |
| bootlog `boot`, `ram` | 196,608 | protected boot capture from the first klog line |
| black-box `pending` | 65,536 | capture for early panics, before any disk binds |
| serial `uart_log` | 65,536 | UART ring from `serial_boot_init`, before `pmm_init` |
| netlog `early` | 32,768 | network-log queue from the first record |
| pmm `bitmap` | 24,576 | the page allocator's own state |
| lwIP `memp_memory_PBUF_POOL_base`, `PPP_PCB` | 216,338 | upstream static pools (see above) |
| Savage 2D `engine` (s3savage/owner.c) | 35,032 | 203 uses on presenter/IRQ paths of the T23's driver; lowmem2's decision kept pending a dedicated audit |
| `.rodata` tables (`folds`, `radeon_ids`, `mga_g400_firmware`) | 61,302 | constants |

Audited and not moved in this round (each needs its own lifecycle work; none
is needed before the allocator): `fs/mount.c` `system_storage` (231,648) and
`system_pagefile` (20,724), `fs/owner_system.c` `sys` (80,124),
`audio/vm_source.c` `vm_slots` (70,816), `display_present.c`
`band_source`/`band_native` (65,536), `proc/lease_input.c` `lease` (47,272),
`drivers/joystick_settings.c` `controllers` (45,408), `drivers/ata.c`
`channels` (39,424), `vm/dosvm_programs.c` `owner` (27,992),
`vm/dosvm_cdaudio.c` `svc`/`slots` (50,172), `vm/dosvm_image.c` `iv`
(21,220, `.data`), `proc/win32/syscall.c` `w32_activity_queue` (19,456),
`audio/midi_service.c` `queue` (16,384), the QEMU probe fixtures
`title_obs` (24,956), `play_runtime` (16,984) and `fault_disk` (16,784), and
display records under 8 KiB (VMware SVGA 2D `engine` 4,540, VESA `xddx`
7,152, tdfx `qualification.inv` 3,344, family engines under 2 KiB).

### Kernel-only measurement

`nice -n 19 python3 -B scripts/build_kernel.py` in the worktree (pinned
toolchain, unchanged guard, FPU/SIMD audit passed). The before figures are
the integration tree's ELF of the same kernel sources (`cc56dc839`).

| Measurement | Before | After |
| --- | --- | --- |
| `.data` | 123,080 bytes | 48,280 bytes |
| `.bss` | 4,255,744 bytes | 2,547,712 bytes |
| `__kernel_end` (physical end) | `0xc0cf9000` (`0x00cf9000`) | `0xc0b49000` (`0x00b49000`) |
| boot-map headroom (required 2,097,152) | 2,088,960 bytes (fails) | 3,858,432 bytes (passes) |
| data/bss objects of 16 KiB or more | 74 | 28 (1,678,590 bytes) |

The image shrank by 1,769,472 bytes (432 pages); the headroom is 1,769,472
bytes above the failing tree and 712,704 bytes above the 3 MiB target. The
moved state still exists at run time, outside the boot map, only for present
devices and started subsystems. Kernel ELF SHA-256 after the change:
`69724169fd6e9823f705d45c14a034a4d857f53cb27da741170019371c907f1f`
(kernel-only evidence: no image, QEMU or hardware run).

`tests/host/test_kernel_boot_statics.py` now compiles every unit of this
round (plus the AGP and ACPICA recipe units) and fails on any data or bss
object of 16 KiB or more outside its `KEPT` (by decision) and `REMAINING`
(audited, not yet moved) lists.
