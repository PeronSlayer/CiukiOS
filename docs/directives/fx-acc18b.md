# fx-acc18b: beta-img18 acceptance failures, second set (DOS program uninstall, small download save)

- **Written:** 2026-11-04 16:55 by the lead. Implementer: Codex `gpt-6.1-sol`, effort `xhigh`.
- **Worktree:** `/home/peronslayer/Desktop/CiukiOS-wt-fx-acc18b`, branch `wt/fx-acc18b` from `wt/beta-img19` (the integration line in progress). The uncommitted fx-dlcreate host regression (report `build/codex/fx-dlcreate-report.md`) is applied in the worktree; keep it.
- **Evidence:** beta-img18 acceptance (image `02312b0e…`, profile `qemu-t23`); run directories in the worktree under `build/codex/acc18b/<case>/`:
  - `acc-uninstall-dos`: `step list-after: timeout after 180 s waiting for ^\[user \d+\] \[control\] programs count=[1-9]\d* more=\d removable=\d+ digest=[0-9a-f]{8} dos=0 result=0$` (passed on earlier beta images; see fx-accuninst reports and docs/validation);
  - `beta-download-small`: `step save: timeout after 30 s waiting for ^(?:\[console\] )?\[netsurf\] download event=saved bytes=1024$`. On img17 the first step failed; fx-dlcreate showed img18 fixes that, so img18 now reaches Save and fails there.

## Do

For each case: what the serial log proves, root cause in the product (or a proven-wrong case expectation, with the reason), fix with host regressions that fail on the old code, audit of the whole class (other control-panel listing paths after a removal; other download dispositions and save paths). Check whether anything merged into beta-img19 already changes the behaviour.

## Rules

Those of `launch-codex.sh`. Host tests only (`nice -n 19`). List the exact acceptance commands the lead must rerun. Report in `build/codex/fx-acc18b.md`.
