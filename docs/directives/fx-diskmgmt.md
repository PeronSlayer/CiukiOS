# fx-diskmgmt: Disk Management (create, format and mount partitions in unallocated space)

- **Written:** 2026-11-04 11:45 by the lead. Implementer: Codex `gpt-6.1-sol`, effort `xhigh`.
- **Worktree:** `/home/peronslayer/Desktop/CiukiOS-wt-fx-diskmgmt`, branch `wt/fx-diskmgmt` from `wt/beta-img18`.
- **Source:** owner trial of beta-img18 on real hardware (2026-11-04). The ready image's C: is 512 MiB; the owner could not install Half-Life for lack of space and asked for a partitioning tool "like Windows' create and format" or diskpart. Today Terminal `FDISK` (G29c, `apps/terminal/disktools.c`, `sdk/libdisk/partition_tool.*`) refuses disk 0 conservatively, Files' Format (G29) handles only removable media, and there is no graphical tool (`docs/design/os-feature-inventory.md` rows ST-8, FM-33).

## Goal

A user with a larger disk than the written image can, from the desktop, create a new partition in the disk's unallocated space (including the system disk, outside every existing partition), format it FAT32 with a label, and use it as a new drive letter, without touching existing partitions and without data loss on any failure.

## Implement

1. **Disk Management** program under Start > Programs > Accessories > System Tools (and the Control Panel Administrative/System area if one exists), administrators only (XP-class roles: Standard and Guest see it read-only or refused, as the security contract requires). Window: one row per disk (model, capacity) with a proportional bar of its partitions and unallocated regions; per partition: letter, label, file system, size, free space, status (system, active, healthy). Actions on unallocated space: **New Partition** (size, primary or logical in an extended partition, defaulting to all free space); on a non-system data partition: **Format** (FAT32 with label, quick/full), **Delete Partition** (with the destructive confirmation and backup warning FDISK already uses); **Refresh**. No resize of existing partitions.
2. Use the existing `sdk/libdisk` partition tool and FAT32 formatter (`pt_*`, `format.c`) and the kernel's exclusive lease and FAT formatter paths; do not write a new partition-table or FAT writer. Allow disk 0 only for operations that do not touch the active/system partition or any mounted volume: creating entries in unallocated space, deleting/formatting non-system unmounted data partitions. Keep every existing refusal (system volume, mounted/busy volume, overlap, LBA28 ceiling) and the revalidation under the exclusive lease.
3. **Mount without restart when the kernel allows it:** after creating and formatting a partition, rescan the disk and attach the new volume at the next free letter through the existing mount/media path; if a rescan of a disk with a mounted system volume is not supported, say "Restart the computer to use the new drive" and make the new partition mount at the next boot. Research how Windows 2000/XP Disk Management and Windows 98 FDISK/FORMAT behave (Resource Kit `build/rskt/wrkc10_*.htm`, Microsoft documentation) and record the decision.
4. Terminal `FDISK` gets the same disk-0 rule (new partitions only in unallocated space; never the system partition), and `FORMAT d:` for an unmounted fixed FAT data partition if missing.
5. Update `docs/design/disk-maintenance.md` and the inventory rows ST-8/FM-33.

## Host proof

Host tests on file-backed disks: create primary and logical partitions in free space of a disk whose first partition is the mounted system volume, refusal of any overlap or system-partition edit, format and fsck-clean result (independent fsck/mtools as the existing tests do), power-cut/failed-write behaviour leaves the original table and data intact, letter assignment after rescan, role refusal for Standard/Guest, and the UI flows (create, format, delete, refresh) through the real toolkit with frame review. ABI oracle rows for any new record.

## Rules

Those of `launch-codex.sh`. Host tests only (`nice -n 19`). List the exact QEMU command the lead must run (a QEMU disk larger than the image). Report in `build/codex/fx-diskmgmt.md`.


## Lead amendment (2026-11-04 15:25): failure atomicity

The requirement "original table and data intact" means: (1) the data of every partition other than the target is never written, on success or failure; (2) after a failed write or a power cut at any point, the partition table on disk is either the complete original table or the complete new one, never a mixture, using the single-sector publication order with the parent pointer sector written last as the commit point; (3) the target region (new partition in unallocated space, or a partition being formatted or deleted) may hold any content after a failure, and a partition being formatted is left unmountable rather than half-valid (type or boot sector published last). Windows Disk Management gives the same guarantees and no more. Record this in docs/design/disk-maintenance.md and prove (2) with a cut at every write of the sequence.
