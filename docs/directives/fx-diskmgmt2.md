# fx-diskmgmt2: Disk Management like Windows — correct FAT32 cluster size, no boot hang on large volumes, new drive without restart

- **Written:** 2026-11-05 11:05 by the lead. Implementer: Codex `gpt-6.1-sol`, effort `xhigh`.
- **Worktree:** `/home/peronslayer/Desktop/CiukiOS-wt-fx-diskmgmt2`, branch `wt/fx-diskmgmt2` from `wt/beta-img23`.
- **Owner's trial of beta-img23 on real hardware (2026-11-05):** after creating and formatting a new partition with Disk Management, the next boot hangs at the splash screen. The owner also requires Windows behaviour: **no restart must be needed to see the new drive.**
- **Evidence (lead, read-only on the trial disk):** 64,023,257,088-byte disk; `sdc1` type 0x0C active at LBA 2048, 535,822,336 bytes (system C:); `sdc2` type 0x0C at byte offset 1,048,576 sectors (LBA 1048576), 63,486,386,176 bytes (59.1 GiB), FAT32, volume ID 0000-0001, empty label. Linux mounts it with **512-byte clusters** (`stat -f`: block size 512, 122,059,364 blocks), i.e. about 122 million clusters and a FAT of about 466 MiB per copy. The boot log of the trial is in the worktree at `build/codex/t23-img23-BOOT.LOG`: Disk Management (pid 10) formatted and released the lease, no new drive letter was attached in that session, and the restart requested at the logon screen is the last record; the hung boot wrote no log.

## Implement

1. **Cluster size like Windows.** The FAT32 formatter (`sdk/libdisk` format path used by Disk Management, Terminal `FORMAT` and Files' Format) must choose the cluster size from Microsoft's default table for FAT32 (Microsoft KB 140365 "Default cluster size for NTFS, FAT, and exFAT" and the FAT32 specification `fatgen103`): 512 MiB–8 GiB 4 KiB, 8–16 GiB 8 KiB, 16–32 GiB 16 KiB, above 32 GiB 32 KiB (verify the exact boundaries in the sources), honour an explicit allocation-unit choice in the UI if offered, and refuse a geometry outside FAT32's cluster-count limits. Regression: a 59.1 GiB volume formats with 32 KiB clusters and a FAT of a few MiB; independent `fsck.fat`/mtools checks pass.
2. **No boot hang on any valid FAT32 volume.** Mounting a large or many-cluster FAT32 volume at boot must never block the splash or the desktop: trust a valid FSInfo free count and next-free hint, compute the free count lazily on a background worker when FSInfo is invalid, bound all mount-time FAT work, and keep the existing volume-integrity rules. Regression with a volume like the trial's (512-byte clusters, 122 M clusters, sparse file-backed) mounted within the boot budget.
3. **New drive without restart (Windows Disk Management behaviour).** After New Partition + Format on any disk, including the system disk, the new volume appears at the next free letter immediately, in Files/My Computer and the desktop, without restart; Delete Partition removes the letter at once. Use the kernel's existing partition rescan/attach path; make it work for the system disk outside the system partition, under the exclusive lease and with the atomicity rules of fx-diskmgmt. Remove the "Restart the computer to use the new drive" fallback for this case. Research Windows 2000/XP Disk Management (Microsoft documentation) and record the decision in `docs/validation/fx-diskmgmt2.md`.
4. **Volume label** typed in the Format dialog is written to the boot sector and the root directory label entry (the trial volume has none: check whether the UI skipped it).

## Host proof

File-backed disks: cluster-size table across the boundaries; boot-mount time bound for the trial geometry; create/format/attach without restart on a disk whose first partition is the mounted system volume; delete/detach; power-cut cases keep the fx-diskmgmt guarantees; UI flows with frame review. List the exact QEMU command the lead must run (a 64 GB sparse disk with the img23 system partition).

## Rules

Those of `launch-codex.sh`. Host tests only (`nice -n 19`). Report in `build/codex/fx-diskmgmt2.md`.
