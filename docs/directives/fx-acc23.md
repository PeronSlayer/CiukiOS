# fx-acc23: beta-img23 acceptance failures (Duke Nukem II delivered audio, Cosmo return)

- **Written:** 2026-11-05 09:40 by the lead. Implementer: Codex `gpt-6.1-sol`, effort `xhigh`.
- **Worktree:** `/home/peronslayer/Desktop/CiukiOS-wt-fx-acc23`, branch `wt/fx-acc23` from `wt/beta-img23`.
- **Evidence:** img23 acceptance (`acc-t23`, profile `qemu-t23`); complete run directories in the worktree under `build/codex/acc23-runs/<case>/`:
  - `acc-dos-duke2`: `acceptance checks failed: delivered-audio` — recurring on img21 and img23 although fx-acc18 added Creative ADPCM decoding; the gameplay exploration of Duke II passes.
  - `acc-dos-cosmo`: `step returned: timeout ... dosbox: program returned` — new on img23 (Cosmo passed the img23 gameplay exploration and earlier acceptances).
  - `acc-dos-hocus` (result only): calibration image mismatch, expected (recalibration pending).

## Do

For each: what the serial proves (`[dos-output]`, `[vm-audio]` play_dma/hz/units, SB DSP commands, keyboard records), root cause in the product or a proven-wrong case expectation, fix with host regressions that fail on the old code, class audit. Compare Duke II's audio commands with the fx-acc18 ADPCM paths (2-, 2.6- and 4-bit, reference/continuation, auto-init) and with what the delivered-audio check requires.

## Rules

Those of `launch-codex.sh`. Host tests only (`nice -n 19`). List the exact acceptance commands the lead must rerun. Report in `build/codex/fx-acc23.md`.
