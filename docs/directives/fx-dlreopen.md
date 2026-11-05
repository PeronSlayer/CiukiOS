# fx-dlreopen: NetSurf small download — reopen step after a successful save

- **Written:** 2026-11-05 12:55 by the lead. Implementer: Codex `gpt-6.1-sol`, effort `high`.
- **Worktree:** `/home/peronslayer/Desktop/CiukiOS-wt-fx-dlreopen`, branch `wt/fx-dlreopen` from `wt/beta-img24`.
- **Evidence:** img23 acceptance, case `beta-download-small`; complete run directory in the worktree at `build/codex/beta-download-small/`. The download now completes and saves (`download event=create quota=268435456`, `complete bytes=1024`, `saved bytes=1024`). The next step fails: `step reopen: timeout after 30 s waiting for ^\[user \d+\] \[desktop\] window .*...` (see `result.json` and the suite case in `tests/suites/acc-t23.json`). History: fx-dlcreate, fx-acc18b and fx-integ19 round 4 fixed the earlier steps.

## Do

Find what the reopen step expects (opening the saved file from the download dialog or Files, which window), what the serial shows after `saved`, and whether the product or the case is wrong. Fix the product with host regressions that fail on the old code, or justify a case change with evidence. Audit the other download cases (`beta-download.json`).

## Rules

Those of `launch-codex.sh`. Host tests only (`nice -n 19`). List the exact acceptance command the lead must rerun. Report in `build/codex/fx-dlreopen.md`.
