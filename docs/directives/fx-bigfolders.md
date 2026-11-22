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
