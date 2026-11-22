# fx-rtfm — runtime checks for the Files/Explorer, common dialog and file-interchange rows (2026-11-22 18:35)

Model claude-opus-5-5, effort high. Worktree ~/Desktop/CiukiDEV/CiukiOS-wt-rtfm (branch wt/rtfm, integration head).
No commits, no git commands that change the index or history, no QEMU, no image builds (the lead runs QEMU and the trial
machine self-test). Beta item 10 of build/codex/beta-gap-audit-2026-11-22.md: no inventory row is "done (runtime)";
149 rows of config/area-selftest.lst carry `gap=no_runtime_check_yet`.

## Work

1. Read docs/design/area-selftest.md, docs/directives/fx-area-selftest.md, apps/areatest/model.c,
   scripts/test/area_selftest.py and the check kinds at the top of config/area-selftest.lst.
2. Give every FM row (24), CD row (6) and XF row (6) that has `gap=no_runtime_check_yet` a runtime check that proves
   the row's behaviour on the running system (open the program/folder/dialog, perform the operation, verify the
   result through the logs the kinds already read; add a check kind only if none fits, implemented in the self-test
   runner and its host tests). Checks must be safe on the owner's installed trial machine: work only in a scratch
   folder the check creates and removes, never touch user documents, never need media that is not present (skip
   with a reason when a device is absent, e.g. floppy).
3. Where a row cannot be checked at run time at all, replace `no_runtime_check_yet` with the concrete reason.
4. Bounds (`bound=` ms) realistic for the trial machine (Pentium III 1.2 GHz class): use the timings of the existing
   checks as reference, not QEMU.
5. Host tests of the runner/model and area_selftest.py validation green; report build/codex/fx-rtfm-report.md with the
   list of new checks, what each proves, and the command the lead uses to run only these checks (ciuki-areatest).

## Lead decisions on round 1 (2026-11-22 18:58) — round 2

Round 1 committed (fda83d291) and merged (ee65caef3).
1. The self-test must not change the owner's own Undo history: Files gets a private Undo context for operations started
   by the self-test (an argument areatest passes when it opens Files, never reachable from the normal UI), so the
   user's Undo levels are untouched; the Recycle Bin round trip of the scratch file stays (it is part of what FM rows
   prove). Host test proving the user's Undo is unchanged after the checks.
2. w32.dialogs: accepted; the lead runs dialogs-exercise.exe in QEMU (f5-core) at the next build and reports back.
3. Duplicate access keys (your Recycle Bin finding: Restore and Empty Recycle Bin both E in English) are a class:
   checklist item "38 EN contexts with duplicate access keys". Add an l10n lint that fails on two items with the same
   access key in one menu, dialog or property page (EN and IT catalogues, plus native menus built in code), fix every
   duplicate it finds following the Windows 98 English and Italian resources (shell32/explorer/comdlg32 menus of the same
   name as reference), and keep the lint in tests/host/l10n.
4. Fixtures for XF-1..XF-4, CD-8 and FM-3 (Files arrangement record): yes, in this round — small sample files created by
   the check in its scratch folder where possible (.reg, .ini, .lnk, .zip as each row needs), a Win32 fixture that opens
   the common file dialog for CD-8, and a Files log record of the icon arrangement for FM-3.
5. Rerun area self-test host tests, l10n lint/check, Files/desktop suites; report.

## Lead decisions on round 2 (2026-11-22 21:05) — round 3, last

Round 2 committed (baf3f77ba) and merged (695900089; apps/files/app.c sort conflict resolved: files_sort of the
integration + your arrange_record). The integration line (with fx-bigfolders' rewritten Undo journal: unlimited levels,
spill files, per-session clearing in round 3) is now merged into this worktree as well.
0. FIRST: make sure the private self-test Undo works with the rewritten journal (spill files go to the private journal's
   folder, cleared with it; the user's journal byte-identical); rerun private_undo_tests and the Files Undo suites.
1. LoadImage(IMAGE_ICON/IMAGE_CURSOR/IMAGE_BITMAP, LR_LOADFROMFILE) from a stand-alone file: implement it in the Win32
   user layer as Windows does (Wine user32 cursoricon.c as reference: .ico/.cur directories, best size/depth selection,
   LR_DEFAULTSIZE), with tests; then the XF icon check also loads a stand-alone .ico.
2. XF-5: if the Registry Editor supports REGEDIT /E and REGEDIT file.reg (/S) from the command line as Windows 98 does,
   add a check that exports a scratch key and imports it back in a scratch key; if not, implement those switches
   (Win98 regedit command line) and add the check. XF-6 keeps its reason.
3. Access keys chosen from memory (Se&nd To, Cop&y Disk, Empty Recycle &Bin, Set as De&fault, any other): verify each
   against Wine's shell32/explorer resources (and Windows 98 Resource Kit text in build/rskt/ where it shows menus);
   correct those that differ.
4. test_deskui.test_files_properties fails only in the full suite: find the order dependency and fix it.
5. Rerun area self-test tests, fixtures, l10n check/lint, Files/desktop/deskui suites (full deskui run), Control Panel,
   NetSurf pinned-frame suites; report.

## Lead decisions on round 3 (2026-11-22 22:50) — round 4 (small, last)

Round 3 committed (merge after the running canonical build). REGEDIT /E without a key refused: accepted for now.
1. Open With: use "Open Wit&h..." (the Windows XP English key) if it collides with nothing in that menu; Italian the
   same rule against the Italian menu.
2. .reg files: Files' double-click/Merge association runs the Registry Editor import with the Windows 98 confirmation
   ("Are you sure you want to add the information in <file> to the registry?") and the completion/error message boxes;
   without /S from the command line inside the desktop session the same message boxes, with /S silent.
3. apps/terminal/admin_system.c:657 unmarked string (lint/test_apps): mark it or l10n-ignore it as appropriate.
4. The 20 Control Panel frames that list the workstation's real "/" in an Open dialog: give that dialog a fake root in
   the test fixture so the pins do not depend on the host; re-pin after review.
5. Rerun l10n, area self-test, regedit, Files, Control Panel frame suites; report.
