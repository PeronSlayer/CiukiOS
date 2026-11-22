# fx-bigfolders — folders of any size in Files, the file dialogs and the desktop (2026-11-22 09:42)

fx-usbstick made the file systems (exFAT, NTFS, FAT) list directories of any size, but the shell still stops: Files at
4,096 entries and the toolkit's Open/Save dialog at 512, and that limit sizes desktop structures. A camera stick or a
game folder easily exceeds it; Windows 98's Explorer and common dialogs have no such limit (they page through the
folder). Area method: list any folder completely in Files (all views, sorting, selection, type-ahead, Select All,
copy/move/delete of thousands of items, status bar counts), in the toolkit dialogs and in the Win32 common dialogs
path the desktop serves, and the desktop icons; memory bounded for a 512 MB machine (virtualised list views that keep
only visible rows' details, the way Windows' owner-data list views do), first rows shown at once and the rest filled
progressively. Measure with 10,000- and 50,000-entry fixture folders on the T23 cost model (first frame, scroll, sort).
Model claude-opus-5-5, effort high. Base wt/beta-img53L (head at launch). Worktree ~/Desktop/CiukiDEV/CiukiOS-wt-bigfolders.
No commits, no QEMU, no image builds. Suites green (Files, toolkit dialogs, desktop, frame goldens re-pinned only after
review), report build/codex/fx-bigfolders-report.md with the trial checks.

## Lead decisions on round 1 (2026-11-22 13:16) — round 2

Round 1 committed on wt/bigfolders.
1. Undo for operations on any number of items (Windows keeps the whole list; spill it to a file if memory needs it), no
   dropping of earlier levels.
2. Find results without the 4,096 cap.
3. Progressive fill with "Loading...": accepted.
4. Large folders follow the directory-change watches (the same ones the Start menu uses since fx-animfluid) instead of a
   polling interval that grows with the size.
5. Files keeps formatted text only for visible rows, as the dialogs do.
6. Briefcase, Update Centre and the Image Viewer move to the streaming lister; the Image Viewer's next/previous covers the
   whole folder (no 256-name limit).
7. The dialogs fill progressively too (no 0.5 s one-shot read at 50,000); Desktop Line Up not quadratic.
8. Check the Win32 side: FindFirstFile/FindNextFile and Wine's common dialog (shell32 enumeration) list a 50,000-entry
   folder completely, host test.
9. Suites green, report with the 50,000-entry figures on the T23 model.
