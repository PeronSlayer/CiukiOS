# GNU parted 3.6 FAT resizer in CiukiOS: port notes

The resize algorithm is GNU parted's, unchanged in substance: libparted's own
probe of the BPB, cluster-information walk, cluster duplication
(`clstdup.c`), new FAT construction, directory tree reconstruction, boot
sector and FSInfo generation (`resize.c` `fat_resize`) and the resize
constraint (`fat.c` `fat_get_resize_constraint`). CiukiOS supplies the
libparted subset the code is written against (`apps/fatresz/parted/`:
`include/parted/*.h`, `ped_shim.c`, freestanding `libc/` headers) and the
glue (`src/kernel/fs/fatresize.c` (GPL-2 kernel journal only)): block I/O on the whole disk through the
resize journal, the partition-table entry, progress and cancellation.
The glue also lets the caller rewrite records that name the volume's physical
layout inside the same journal, after libparted built the new file system
(fx-resizeowner: `fatresize_services.relocate_records`,
`src/kernel/fs/resize_records.c`); libparted itself is unchanged by this.

Changes to the upstream files (each marked `CiukiOS port note Cn`, C1-C11):

| Note | File | Change | Reason |
| --- | --- | --- | --- |
| C1 | `fat/calc.c`, `fat/calc.h`, `fat/resize.c` | `fat_min_reserved_sector_count(FAT32)` returns `ciuki_fat32_reserved_sectors` (the resized volume's own reserved count, at least upstream's 32) and is `pure` instead of `const`; `create_resize_context` puts an even alignment into the two FATs instead of the reserved area | Upstream rewrites every FAT32 volume with 32 reserved sectors plus the alignment. CiukiOS's system volume keeps its boot-status record (sector 9) and crash recorder (sectors 8, 32-159) in a 160-sector reserved area that `blackbox_bind` requires exactly. The cluster offset, and therefore libparted's alignment of old and new clusters, is the same as upstream's. |
| C2 | none (headers) | `PED_ASSERT` and `exit()` (in `table.c` `fat_table_get`) abandon the operation through the glue's guard (`__builtin_longjmp`), and every `ped_malloc` block is listed so the whole operation's memory is released | A failed assertion must not stop the kernel or a test process; nothing is committed before the guard is left, so the disk keeps its old layout. |
| C3 | none (`ped_shim.c`) | `ped_exception_throw` answers with a fixed policy instead of an interactive handler: keep the FAT type (`ask_type`), leave an invalid CHS geometry unchanged (Ignore), Cancel every other question | Disk Management has no dialog for libparted's questions; a refusal leaves the old layout. |
| C4 | `fat/bootsector.c` | `fat_boot_sector_generate` keeps the OEM name and volume label of the boot sector it is given (upstream writes `MSWIN4.1` and `NO NAME`) | The resized volume keeps its label (`CIUKIOS`, `DATA`...). |
| C5 | `fat/clstdup.c` | `ped_timer_update(timer, 1.0 * done / total)` becomes `ped_timer_update_ratio(timer, done, total)` | The kernel is built without FPU code (`-mno-80387`). |
| C6 | `filesys.c` | The HFS and HFS+ entries of the dispatch tables are removed | Only the FAT resizer is vendored. |
| C7 | `labels/misc.h` | Replacement: `generate_random_uint32` without libuuid; `is_linux_swap` dropped | `fat.c` includes it only for `fat_create`'s serial number, which CiukiOS never calls. |
| C8 | `fat/count.c` | `flag_traverse_dir`'s 4 KiB path buffer is `static` | The recursive frame exceeded the kernel's 4096-byte frame limit; a child's path extends its parent's, so one buffer is enough. |
| C9 | `fat/traverse.c` | `fat_traverse_begin` refuses directories nested more than 96 levels or paths over 3000 bytes | The directory walks recurse once per level on a fixed kernel stack and build paths in 4 KiB buffers. |
| C10 | `fat/calc.c` | `fat_min_cluster_count(FAT32)` is 65525 instead of 0xfff0 (65520) | Microsoft's FAT specification 1.03 ("FAT Type Determination") reads a volume with fewer than 65525 clusters as FAT16 whatever its BPB says, so upstream could shrink a FAT32 volume to 65520-65524 clusters that every other implementation misreads. Such a size is never computed (fx-accextend round 2). |
| C11 | `fat/fat.c` | `_test_resize_size` (the binary search behind `fat_get_resize_constraint`) tries only the volume's own FAT type | CiukiOS never converts the type (`ped_shim.c` answers the type question with "keep"; `fatresize.c` refuses a change). Upstream also accepted a FAT16 layout for a FAT32 volume, which put the reported minimum size at about half of the real one (a 1 GiB FAT32 volume with 1 MB of data reported 65,849 sectors = 32 MiB, host test `test_fat32_shrink_never_below_65525_clusters`). |

Not changed: libparted only shrinks cluster sizes and never makes FAT32
clusters smaller than 4 KiB (`calc.c` `fat_min_cluster_size`), so FAT32
volumes with smaller clusters are refused with libparted's own message, as
with upstream `fatresize`; a shrink below 65525 clusters is refused by C10
(the glue says so first: `fatresize_fat32_floor`).
`fat_table_alloc_cluster` keeps upstream's wrap-around search.

The private port headers now use libc's snprintf/vsnprintf directly instead
of mapping them to kernel formatters. No kernel C object is linked into the
utility. This changes only the port headers, not upstream sources.

The native utility build (`apps/fatresz/build.py`) compiles and localizes the
vendored symbols into `/System/fatresz` (GPL-3.0-or-later). None of these
sources, port headers or objects enter the kernel. The independent utility
uses only the OS block-job system call; its libparted structures stay private.

fx-isoresize changes no upstream file. The port directory moved from
`src/kernel/fs/fatresize/` to `apps/fatresz/parted/`; ped_shim.c's bridge include
now names `bridge.h` directly. C1–C11 above are the complete upstream changes.
