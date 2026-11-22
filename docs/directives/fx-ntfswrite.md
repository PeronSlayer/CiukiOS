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

## Lead decisions on round 1 (2026-11-22 12:05) — round 2

Round 1 committed on wt/ntfswrite (aad6a7697).
1. Compressed files: port LZNT1 compression and compressed-file write/truncate from ntfs-3g / Linux ntfs3 as a whole
   (their compression units, sparse holes, the compressed attribute flag), so writes and truncation work as on Windows;
   no EROFS. New files in a compressed folder are created compressed (Windows' default).
2. New security descriptors go into $Secure ($SDS with its mirror, $SII/$SDH entries) as Windows and ntfs-3g do.
3. Crash residue: the two new leak windows are acceptable if chkdsk reclaims them (as ntfs-3g); say so in the docs.
4. Large scratch images never in /tmp (it is RAM): use the worktree's build/ directory.
5. Suites green, report.
