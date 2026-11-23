# fx-bootmap — kernel image headroom: per-device driver state allocated at probe, large resident buffers out of BSS (2026-11-22 17:30)

Model claude-opus-5-5, effort xhigh (kernel). Worktree ~/Desktop/CiukiDEV/CiukiOS-wt-bootmap (branch wt/bootmap, from
the integration head cc56dc839). No commits, no git commands that change the index or history, no QEMU, no image builds
(the lead builds). Kernel files compile with scripts/kernel_compile.py (4 KiB frame limit) before the report.

## Problem

The canonical build of cc56dc839 stops at the boot-map guard of scripts/build_kernel.py:
`__kernel_end=0xc0cf9000 (physical end 0x00cf9000) ... remaining boot-map headroom=2088960 bytes, required=2097152
bytes below the 16777216-byte (16 MiB) boot-map limit`. .bss is 4.26 MB, .data 123 KB, .text 6.9 MB. More kernel code is
about to land (exFAT mkfs of exfatprogs, hang watchdog, NTFS round 4, more Mesa/DRM families), so a few pages are not
enough: the image must shrink structurally.

74 static objects of 16 KiB or more total 3.43 MB (llvm-nm --size-sort -S on build/f0/VMM.ELF of the integration tree,
/home/peronslayer/Desktop/CiukiOS-wt-beta-img53L/build/f0/VMM.ELF, 17:23). Examples: per-family GPU state that exists
for every family although one card is present — i810 i8103d_owner.c `device` 86 KB and i810/driver.c `engine` 70 KB in
.data, mach64_3d_owner.c 64 KB, unichrome3d_owner.c 41 KB, savage3d_owner.c 34 KB + s3savage/owner.c `engine` 35 KB,
vmwaresvga3d 8 KB, agp linux_port.c `devices` 10 KB; net.c `devices` 52 KB; console.c `hist` 247 KB, mount.c
`system_storage` 231 KB, bootlog.c `boot` 128 KB + `ram` 64 KB, signal.c `signal_threads` 102 KB, dosvm_network.c
`networks` 85 KB, owner_system.c `sys` 78 KB, audio vm_source.c `vm_slots` 69 KB, blackbox.c `pending`/`replay` 128 KB,
serial.c `uart_log` 64 KB, lease_input.c 46 KB, lwip_handoff.c 48 KB, lwIP PBUF pool 194 KB.

## Work

1. Do what Linux does: driver state of a device is allocated when the device is probed (kzalloc in probe, freed on
   remove), not reserved statically for every supported family. Apply it to every graphics family (2D drivers, 3D
   owners, AGP), network drivers and any other per-device driver state, allocating from NORMAL memory through the
   kernel's allocator at probe time, with probe failure paths that free it. Initialized tables in .data that are really
   per-device (i810/driver.c `engine`) become const templates copied into the allocated state, or move to .rodata.
2. Audit every other static object of 16 KiB or more: anything not needed before the memory manager is up (histories,
   pools, per-VM/per-slot arrays, lwIP pools if lwIP's own allocation options allow it) moves to allocation at its
   subsystem's init, sized as today. Objects that must exist before the allocator (early console, boot log, black-box
   capture needed for early panics) stay, and each is listed with the reason in the report. Keep behaviour identical:
   same sizes and limits, failure to allocate at init handled as each subsystem handles its other init failures.
3. Target: the guard passes with at least 1 MiB more headroom than today (headroom >= 3 MiB). Print the before/after
   sizes (.data, .bss, __kernel_end) in the report. Do not change BOOT_MAP_LIMIT, the required headroom or the
   guard itself.
4. Host tests: kernel host suites (scripts/test/host_kernel_tests.sh) for every subsystem touched, the display
   driver/3D owner tests (tests/host/test_render3d.py, savage/i810/mach64/unichrome owner tests), net, lwIP, audio, fs
   mount, console/bootlog/blackbox tests. Report build/codex/fx-bootmap-report.md.
