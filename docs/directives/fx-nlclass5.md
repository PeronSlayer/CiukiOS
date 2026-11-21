# fx-nlclass5 — native-layout classification after the 2026-11-21 merges

Base wt/beta-img53L (2952f725d: fx-endtask, fx-sshdisk, fx-animfluid round 1, fx-sshcmd merged). Worktree
~/Desktop/CiukiDEV/CiukiOS-wt-nlclass5. Model claude-sonnet-5-5. No commits, no QEMU, no image builds.

`python3 -B scripts/native_layout_inventory.py --check-classes --summary` reports unclassified=59 stale=7. Classify
every new hit in config/native-layout-classes.json following the existing rules and the design of the native layout
(docs/design/ — search "native layout", image_layout=1, classes move/reference/retain/view; look at how the same
paths were classified by earlier passes: nlclass3/nlclass4 commits b81435459, 61ac58bbd) and drop the stale entries.
Do not change code to make the check pass. Finish when the check reports unclassified=0 stale=0; run
tests/host tests that read the classes file (grep for native-layout-classes) and report the counts per class and any
line whose class you were unsure of in build/codex/fx-nlclass5-report.md.
