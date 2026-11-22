# fx-ntfswrite — NTFS writes in folders whose index root lives in a secondary MFT record, and the rest of NTFS write (2026-11-22 09:42)

fx-usbstick (round 2) found that NTFS writes are still refused in a folder whose index root is in a secondary MFT
record (attribute list); NTFS sticks and disks are common, and NTFS write is in the 1.0 Beta scope. Audit the NTFS
write engine completely against the NTFS on-disk structures (attribute lists, non-resident index allocations,
$Bitmap/$MFTMirr updates, $LogFile handling/clean marking, sparse and compressed files policy, security descriptors
inheritance, short names) using the ntfs-3g / Linux ntfs3 sources as the reference implementation (port their logic
for each operation rather than inventing it; record file and version), and implement every missing case so that any
folder accepts create/rename/delete/write/extend/truncate, with ntfsfix/chkdsk-clean results on the host (use the
host ntfs-3g tools if installed, otherwise the port's own checker). Power-cut safety as the FAT path. Model
claude-opus-5-5, effort xhigh. Base wt/beta-img53L. Worktree ~/Desktop/CiukiDEV/CiukiOS-wt-ntfswrite. No commits, no
QEMU, no image builds. Report build/codex/fx-ntfswrite-report.md.
