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

## Lead decisions on round 2 (2026-11-22 13:38) — round 3

Round 2 committed on wt/ntfswrite.
1. No 1024-run cap: run lists grow on demand (bounded by memory, mapping-pair decoding streamed if needed) so compressed,
   fragmented or sparse files of any size read and write; host tests with a >1 GiB sparse/compressed fixture.
2. Fresh-cluster unit rewrites and the $Secure rollback: accepted (document the reasons).
3. Compressing or uncompressing an existing file or folder as Windows does: the Compress attribute in the file's
   Properties (Files) and the COMPACT command (/C /U /S /Q /I as Windows XP; on Windows 98 NTFS was not writable, so XP
   is the reference), converting the data in place safely.
4. The credits rows for linux-exfat and linux-usb-storage belong to fx-usbstick (told).
5. The lead runs the f4-media ntfs-compressed-* QEMU cases at the next build.
6. Suites green, report.

## Lead decisions on round 3 (2026-11-22 16:20) — round 4, last

Rounds 1-3 committed (6e82c2ade) and merged into the integration line (87eba0964, clean).
1. Uncompressing holes: as NTFS does for a file without FILE_ATTRIBUTE_SPARSE_FILE, holes become allocated zeros
   (the file is not sparse, so every cluster is allocated); a file that carries the sparse attribute keeps its holes.
   Record the rule and its source in the validation record.
2. COMPACT on a named folder without /S changes only the folder's flag: accepted (matches the documented /C text,
   "directories will be marked so that files added afterward will be compressed").
3. Folder confirmation as a second checkbox in the sheet: accepted for now. Nested modal dialogs in libdeskui are a
   toolkit area of their own, recorded by the lead for after this package.
4. Progress window: yes, as XP "Applying attributes..." (file name, progress bar, Cancel). Cancel stops at a unit
   boundary and leaves every file consistent (converted units stay converted, the flag reflects the real state).
5. Close the remaining gaps:
   - Win32: GetFileAttributes/GetFileAttributesEx/FindFirstFile report FILE_ATTRIBUTE_COMPRESSED (and SPARSE where it
     applies); DeviceIoControl FSCTL_GET_COMPRESSION / FSCTL_SET_COMPRESSION wired to syscall 98 (COMPRESSION_FORMAT_NONE
     / DEFAULT / LZNT1, errors as Windows: ERROR_INVALID_FUNCTION on FAT volumes); GetCompressedFileSize returns the
     allocated size. Wine kernelbase/ntdll sources as the reference for the mapping. Win32 host tests.
   - Files: compressed files in blue, with the XP Folder Options switch "Show encrypted or compressed NTFS files in
     color" (default on, as XP); themes keep their colours readable (use the scheme's accent where blue is unreadable).
6. Rerun the NTFS, VFS, Files, terminal, Win32 file-API and l10n suites; report.

## Lead decisions on round 4 (2026-11-23 01:00) — round 5: merge only (URGENT, tonight's package freeze)

Round 4 committed (4ff6bb774). The lead has started `git merge --no-commit wt/beta-img53L` in this worktree; eight files
conflict: apps/files/app.c, app.h, compress.inc, po/it.po, apps/libdeskui/list.c, tests/host/abi_layout_test.c,
tests/host/desktop/files_properties_test.c, test_deskui.py. The integration line has since: fx-nestdlg (Files' folder
Compress asks "Confirm Attribute Changes" — XP radio buttons — owned by Properties, replacing your second checkbox;
du_dialog constructors return int / DU_DIALOG_REFUSED), fx-bigfolders (virtual list, progressive fill, du_dialog file
state, async sort), fx-renameedit (shared inline editor in the list), fx-rtfm (access keys, private Undo), fx-syscolor.
0. Resolve every conflict keeping both sides: your Applying attributes window runs after the Confirm Attribute Changes
   answer (folder only / folder, subfolders and files); list widget fields of both sides; abi_layout offsets measured on
   the merged tree (i686 offsetof probe; run scripts/test/host_abi_tests.sh); it.po both, msgfmt -c clean; re-pin only
   frames whose change you have looked at.
1. Run on the merged tree: test_ntfs_rw, test_deskui, files properties/Folder Options frames, file operations, kernel32,
   ABI, l10n check. Do not commit (the lead commits the merge). Report briefly — the lead is waiting to freeze.
Decisions on your questions (next round, after the package): 1. yes, mirror the switch to
HKCU\...\Explorer\Advanced\ShowCompColor; 2. yes, colour in the Folders tree, desktop icons and the common file dialogs;
3. pre-existing reds are being fixed by fx-redsa.
