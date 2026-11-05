# fx-acc21: beta-img21 gameplay exploration failures (Shadow Warrior, Wacky Wheels)

- **Written:** 2026-11-05 01:35 by the lead. Implementer: Codex `gpt-6.1-sol`, effort `xhigh`.
- **Worktree:** `/home/peronslayer/Desktop/CiukiOS-wt-fx-acc21`, branch `wt/fx-acc21` from `wt/beta-img22` (= beta-img21 + fx-t20-dospm).
- **Evidence:** img21 exploration (image `334e8c2d…`, profile `qemu-t23`), both failing twice: `step returned: timeout ... dosbox: program returned`. Run directories in the worktree under `build/codex/acc21/<game>/` (serial.log, input-*.png per step, screen-fail.ppm). Shadow Warrior passed on img20 (`e75442ac…`); Wacky Wheels failed on img19 and img20 too. Changes since img20: fx-acc19 rounds 2-3 (REP OUTS lease atomicity; 200 ms catch-up pacing only for collapsed presses), fx-t20-savage-color (BCI copy order for the 3D probe readback and native scanout), fx-t20-dosnative (diagnostics), fx-t20-q3perf, fx-t20-w32api. img22 adds fx-t20-dospm (PVI for ring-3 DPMI clients); check it too, since Shadow Warrior is a DOS/4GW game.

## Do

Compare each run step by step with the input screenshots and serial records (and with the img20 run records referenced in `build/codex/fx-acc19.md` of the main tree), find the cause in the product, fix with host regressions that fail on the old code, audit the class. Never change calibration keys or waits unless the product is proven right and the case wrong.

## Rules

Those of `launch-codex.sh`. Host tests only (`nice -n 19`). List the exact commands the lead must rerun. Report in `build/codex/fx-acc21.md`.
