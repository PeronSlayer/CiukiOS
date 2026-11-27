# fx-ldrresize — the loader refuses a C: extended by Disk Management (L:FAT32): trial machine does not boot

Owner 2026-11-17 on the trial machine (img55, 1 GiB C:): Disk Management extended C: to 9.8 GiB (scheduled). At the next
start the kernel ran the start-up resize successfully (`[resize] start-up disk=0 result=0 ... held=36035 journal=36053
records=554 runs=1`, ScanDisk clean, desktop up). At the FOLLOWING start the loader stopped with the fatal `L:FAT32`
(src/boot/ciukldr/disk.inc fat_error) right after the CPU line. Linux mounts the volume fine (vfat, 9.8 GiB).
Evidence (private, never into tracked paths): /home/peronslayer/Desktop/CiukiOS/legacy/local/physical/upd5-boot-fail-1333/
- `t23-head.bin`: first 64 MiB of the disk (MBR, LBA 2047, the C: VBR, reserved area, both FATs, start of data).
  MBR: type 0x0c start 2048 size 20527104 active; LBA 2047 all zero; BPB: bps 512 spc 8 rsvd 160 nfats 2 hidden 2048
  tot32 20527104 fatsz32 20030 rootclus 24967 fsinfo 1 backup 6.
- BOOT.LOG / BOOT1.LOG / CIUKIST.LOG of the boots.
The QEMU acceptance acc-disk-resize never booted a THIRD time after the start-up resize, so the loader was never exercised
on a resized volume. The canonical hw image is /home/peronslayer/Desktop/CiukiOS-wt-beta-img53L/build/base/img55-hw.img.
Required:
1. Reproduce: build a sparse disk like the owner's (img55-hw then the production resize path / tests/host/fs/fatresize_tool
   to 2048+20527104, or splice t23-head.bin over a sparse 10.5 GiB file for the metadata part) and run the loader on it in the
   existing loader emulation harness (tests/host/test_loader_resize.py and its x86 model) until it reaches the fatal path;
   name the exact failing check (disk.inc/elf.inc/resize.inc line) and why the resize triggers it (cluster renumbering, root
   cluster, FAT size, LBA width, CHS/EDD read beyond 8 GiB, directory chain length, cluster_validate limits, layout_floor_check,
   kernel/system file chains, fs:0x7ca, etc.).
2. Fix the loader (and the resizer if it produces something the FAT32 spec forbids), following the FAT32 spec (Microsoft
   FAT32 File System Specification 1.03) — the loader must boot any valid FAT32 volume our resizer or Windows can produce.
3. Extend acc-disk-resize (scripts/test/disk_resize.py) with a third boot after the start-up resize, and the host loader
   harness with resized volumes of 1, 4, 9.8, 32 and 60 GiB.
4. A safe recovery for the owner's disk: if the fix is loader-only, the update of the loader on his C: is a single file/
   sector replacement — write exact steps (which bytes/files, how to apply from the PC, read-back verification). Do NOT
   write to /dev/sdc yourself.
No QEMU (the lead runs it), no image builds, no commits. Report: build/codex/fx-ldrresize-report.md.
