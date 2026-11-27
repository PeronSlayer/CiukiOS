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

## Lead decisions on round 2 (2026-11-22 18:40) — round 3, last

Rounds 1-2 committed (8109c752b) and merged into the integration line (b28b080bd, clean). The test_file_enforcement
census change is accepted (every find entry point still goes through find_first_scan, which authorizes).
1. Recycle Bin: same bound as folders (text only for visible rows, streaming fill, watch-driven relist).
2. Undo storage: follow Windows — Undo history is per session; it is cleared at logoff/restart and its spill files are
   deleted then (and at the next logon if a crash left them).
3. Single-step delays at 50,000 entries (final merge 243-261 ms, sort by Size 0.33-0.50 s, view switches, type-ahead):
   split across idle steps or a worker like the fill, so no single UI step exceeds one frame budget on the T23 model;
   the view stays responsive (scroll, Esc) while sorting, and shows the sort result when complete.
4. test_memory_footprint fails on the base too: find its cause and fix it if it is in the areas you touched; otherwise
   report what it measures and why it fails, for the lead.
5. Rerun the desktop/accessory/Files suites (with ASan for Files), fs suite, the dialogs; report.

## Lead decisions on round 3 (2026-11-22 22:45) — round 4

Round 3 committed (merge into the integration after the running canonical build).
1. test_memory_footprint: apply both fixes here (the test's fake file system knows files.view; folder_init hands its
   Folder Options read to the polling worker as in your diff).
2. Steps of 18-41 ms at 50,000 entries in Files: accepted for now. Bring these under one frame (16.7 ms on the model):
   the Open/Save and Browse For Folder dialogs (worst step 160 ms), double-click column auto-fit (spread over steps or
   computed from the widest-label cache), icon layout with Auto Arrange off (incremental), and the Recycle Bin's
   0.84 s to its first items at 50,000 (first page before the full read, as Files).
3. Sort behaviour (header at once, old order until done, Esc restores): accepted.
4. Rerun the big-folder, dialog, toolkit, Files, desktop and fs suites; report the step table again.
