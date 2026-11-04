# fx-acc18: beta-img18 acceptance failures (Wacky Wheels return, Duke Nukem II audio, Terminal DPMI host)

- **Written:** 2026-11-04 14:55 by the lead. Implementer: Codex `gpt-6.1-sol`, effort `xhigh`.
- **Worktree:** `/home/peronslayer/Desktop/CiukiOS-wt-fx-acc18`, branch `wt/fx-acc18` from `wt/beta-img18`.
- **Evidence:** the acceptance run of beta-img18 (image `02312b0e…`, profile `qemu-t23`). The run directories (result.json, serial.log, QMP log, screens) are in the worktree under `build/codex/acc18/<case>/`:
  - `acc-dos-wacky`: `step returned: timeout after 120 s waiting for ^\[console\] dosbox: program returned vm=… early=0$`;
  - `acc-dos-duke2`: `acceptance checks failed: delivered-audio`;
  - `acc-dos-terminal`: `acceptance checks failed: dpmi-host`.
  All three passed on earlier beta images (see `docs/validation/` acceptance records and `build/codex/` reports of fx-wackyesc, fx-duke2ready, fx-games20*). img18 integrated, among others, fx-os-devices2 (audio Recording/levels), fx-dosproof3, fx-accellost3 and the perfdos-era DOS changes are not yet in it.

## Do

For each case: find in the serial log what happened, compare with the last passing run's records (the reports and validation records name them), bisect by inspection to the img18 change responsible, and decide whether the product or the case is wrong. Fix the product with host regressions that fail on the old code; change a case only when the product behaviour is right and the case's expectation is proven wrong, and say why. A defect found triggers an audit of its whole class (AGENTS.md).

## Rules

Those of `launch-codex.sh`. Host tests only (`nice -n 19`). List the exact acceptance commands the lead must rerun. Report in `build/codex/fx-acc18.md`.
