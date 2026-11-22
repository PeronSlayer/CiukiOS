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
