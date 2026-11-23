# fx-nlclass6 — native-layout classification after the 2026-11-21 merges (2026-11-21 23:52)

`python3 -B scripts/native_layout_inventory.py --check-classes --summary` on wt/beta-img53L (dc66d4e46) reports
170 unclassified and 7 stale hits (compositor.c, desktop.h/.c, areatest model, scripts/test/disk_resize.py,
savage3d_owner.c, recovery.c, client.c, customize_runtime.inc, config/area-selftest.lst, control/main.c, agp files,
sshd po/patch, files/app.c, libdeskui account_picture.inc, logon.inc, shell.c/h, wine_heap/winnt.h). Same method as
docs/directives/fx-nlclass5.md (read it): classify each hit with the right action (move / view / retain / reference),
folder IDs and reason, fingerprints computed with `native_layout_inventory.fingerprint(row)` from `--format json`,
remove stale entries, one group per reason as the file already does; never classify by blanket rules — read each hit.
Model claude-sonnet-5-5, effort medium. Worktree ~/Desktop/CiukiDEV/CiukiOS-wt-nlclass6. No commits. Only
config/native-layout-classes.json changes (if a hit reveals a real layout defect — a hard-coded path that must follow
the native layout — report it, do not fix code). Done when `--check-classes` exits 0. Report
build/codex/fx-nlclass6-report.md (counts per action, any suspected defects).
