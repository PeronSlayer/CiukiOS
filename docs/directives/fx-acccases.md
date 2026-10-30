# fx-acccases: promoted DOS calibrations become runnable acceptance cases

- **Written:** 2026-10-30 06:12 by the lead. Implementer: Codex `gpt-6.1-sol`, effort `high`. **Priority: the 1.0 Beta acceptance** (acc-t23 must run the 20 DOS titles, not report them NOT_RUN).
- **Worktree:** `/home/peronslayer/Desktop/CiukiOS-wt-fx-acccases`, branch `wt/fx-acccases` from `wt/dos-cal` (`b16016c0c`).

## Finding

wolf3d, keen4 and jazz are calibrated and promoted:
- `tests/dos-titles/install20.json` marks every phase `calibrated`, with reviewer, image, runs and capture hashes;
- their installed trees are pinned in `tests/dos-titles/games20.json` (path, size and SHA-256 only);
- `compare-installed` passes.

Their acceptance cases still cannot run:
1. **Installation cases.** `scripts/test/dos_games.py` `installation_case()` always emits `pending.blocking` and never reads the promoted `calibration` records, so `acc-install-<id>` stays blocked whatever install20 says.
2. **Game cases.** `precheck()` raises `gameplay_calibration_pending` while `games20.json` `calibration` is null. The per-title gameplay calibration (enter, play, quit, and the single checkpoint hash on the image, profile qemu-t23) has no tool path yet, or is not documented. Read `docs/validation/fx-games20-*` and the code to find out which.

## Scope

1. **Installation cases from promotions.** For a title whose phases are all promoted, `installation_case()` builds the case from the promoted steps:
   - the keys, settles and expectations of the reviewed calibration;
   - staging through the same function as the calibration (D:\SYSTEM\MEDIA, plus the C:\MEDIA copy where the step file has it);
   - extraction from the desktop C: journal through `desktop_c()`;
   - the installed-tree comparison against the pin with its policy (config, installer_only).

   Bind the case to the image the calibration ran on, as the f5-15C installer calibration does: a newer image runs the case and reports the result against the pin, it is not blocked. Unpromoted titles stay `pending.blocking`, exactly as today.
2. **Gameplay calibration.** If no tool path exists, add the smallest one consistent with `dos_calibrate.py`:
   - an `explore --gameplay` (or equivalent) over a step file that enters the game, reaches its first in-game screen, captures the checkpoint, quits and closes;
   - a `promote` that fills `games20.json` `calibration` with reviewer, image, profile, run and checkpoint hash.

   `acc-dos-<id>` then runs when it is present. Document the tool in `docs/validation/fx-calibrate-tool.md`.
3. Regenerate the cases (`write-cases`) and show the resulting `acc-install-wolf3d`, `acc-install-keen4` and `acc-install-jazz` in the report.

## Rules

- Never commit or stage. Never run QEMU, `systemd-run` or image builds; use the fake QEMU of the existing host tests.
- Never copy game payload bytes into tracked files.
- Run sequentially with `nice -n 19`:
  - `test_dos_games20`;
  - `test_dos_calibrate`;
  - `test_dos_game_extract`;
  - `test_dos_titles`;
  - `tests.host.test_acceptance`;
  - `dos_games.py validate`;
  - `dos_calibrate.py validate`.
- Report every non-zero exit with its first failing assertion.
- Write the report to `build/codex/fx-acccases-report.md`.
