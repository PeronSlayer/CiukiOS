# fx-gamecal: calibrate the 14 gameplay cases that acc-t23 still reports NOT_RUN

- **Written:** 2026-11-03 21:05 by the lead. Implementer: a Claude Opus agent with QEMU allowed, for the calibration runs only.
- **Worktree:** `/home/peronslayer/Desktop/CiukiOS-wt-fx-gamecal`, branch `wt/fx-gamecal` from `wt/beta-img16` (`dbc67398e`).

## Evidence

**What is missing.** acc-t23 on beta-img15 and beta-img16 reports 14 cases NOT_RUN with `gameplay_calibration_pending`:
- **single-player:** `jazz`, `raptor`, `wacky`, `descent2` (step files in `tests/dos-titles/gameplay/<id>.json`, `verified: false`);
- **IPX host role:** `doom`, `quake`, `rott`, `duke3d`, `heretic`, `hexen`, `descent`, `descent2`, `shadowwarrior`, `terminal`.

**The procedure** is in `docs/validation/fx-calibrate-tool.md`, sections "Single-player gameplay calibration (fx-acccases)" and those after it, including the IPX host and join roles: `generate`, `validate`, `explore`, `review`, `promote` with `--gameplay`.

**The previous runs and failures** of these titles are recorded in `docs/validation/fx-games20-calibration.md`.

## Scope

1. **Calibrate each pending case against the canonical beta-img16 image.** Pass `--image /home/peronslayer/Desktop/CiukiOS-wt-beta-img16/build/f0/ciukios.img`, which is read-only: overlays only, never rebuild it.
   - **Steps:** explore, then review the screens yourself (read the PNGs), then correct the step file and re-explore until every phase passes, then promote with reviewer `Lead`.
   - **Each promoted step file shows:**
     - the game reaching gameplay with audio initialised;
     - real input taking effect;
     - an orderly quit back to the DOS prompt.
2. **IPX host role:** the host side reaches its "waiting for players" or game-start state, following the IPX rules already in the tool. If a role cannot be calibrated, explain why with evidence. If a CiukiOS defect blocks a title (crash, hang, audio failure, IPX failure), do not work around it in the step file. Record it with the run id, the serial lines and the screens in `docs/validation/fx-gamecal.md`, so the lead can write a fix directive.
3. **QEMU rules:**
   - Every run goes through the tool, which uses the runner's capped scopes. Run at most **2 calibration QEMU runs at a time** until the beta-img16 acceptance finishes: while `build/test-runs/acc-t23/` in the beta-img16 tree has a run without `result.json`, or a `qemu-system` process for that tree exists. After that, up to 6 at a time.
   - Check free memory first (`free -g`, keep 4 GiB available).
   - Never leave a `qemu-system` process behind.
   - Delete passing runs' overlays.
   - Do not run the runner-lock host tests (`tests/host/test_runner*`, `test_acceptance.py`).
4. **Tests.**
   - `python3 -B scripts/test/dos_calibrate.py validate --gameplay`;
   - the host tests the tool's doc names for promoted files (`tests/host/test_dos_calibrate.py`), with `nice -n 19`.

## Rules

- Do not commit.
- The report goes to `build/codex/fx-gamecal-report.md` in your worktree, with a table per case: run ids, result, and the defect, if any.
- No commercial payload enters tracked files: step files hold keys and hashes only, as the tool writes them.
