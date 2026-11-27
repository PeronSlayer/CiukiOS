# fx-nlclass7 — native-layout classification after the 2026-11-22 merges (2026-11-22 23:55)

`python3 -B scripts/native_layout_inventory.py --check-classes --summary` on wt/beta-img53L (bf6683b37) reports the
counts in the first lines of the run (hundreds of unclassified and ~68 stale hits from today's lanes: w32fix, xprocwin,
folderids, ntfswrite, hlacc3, anim3d, bigfolders, hangdiag2 (its hits were dropped at the merge: config taken from the
integration side), rtfm, syscolor, nestdlg, renameedit, d3dsav, bootmap, redsb). Same method as
docs/directives/fx-nlclass5.md and fx-nlclass6.md (read both): classify each hit with the right action (move / view /
retain / reference), folder IDs and reason, fingerprints from `native_layout_inventory.fingerprint(row)` of
`--format json`, remove stale entries, one group per reason as the file already does; never classify by blanket rules —
read each hit. Model claude-opus-5-5, effort high. Worktree ~/Desktop/CiukiDEV/CiukiOS-wt-nlclass7. No commits. Only
config/native-layout-classes.json changes (a hit that reveals a real layout defect — a hard-coded path that must follow
the native layout — is reported, not fixed). Done when `--check-classes` exits 0. The lead will merge more lanes
during the night: when you finish, the lead may start `git merge --no-commit wt/beta-img53L` in this worktree and ask
for a last pass on the new hits. Report build/codex/fx-nlclass7-report.md (counts per action, suspected defects).

## Round 2 (2026-11-23 02:35): final pass before the upd12o build

The integration line (now merged into this worktree, fast-forward) gained more lanes since your round 1. Classify the
new hits and remove the stale entries with the same method until `--check-classes` exits 0; only
config/native-layout-classes.json changes. Report the counts. The lead is waiting for this to start the package chain.
