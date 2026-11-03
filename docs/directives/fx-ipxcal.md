# fx-ipxcal: the calibration tool cannot express the IPX host and join roles

- **Written:** 2026-11-03 23:15 by the lead. Implementer: Codex `gpt-6.1-sol`, effort `high`.
- **Worktree:** `/home/peronslayer/Desktop/CiukiOS-wt-fx-ipxcal`, branch `wt/fx-ipxcal` from `wt/fx-gamecal` (`733896b12`).

## Evidence

The ten acc-t23 IPX cases (`acc-ipx-*`) are NOT_RUN with `gameplay_calibration_pending: <title>/host`. fx-gamecal (`docs/validation/fx-gamecal.md`, "IPX host roles") found five obstacles in the tool:
1. Exploration staging accepts only the single-player role (`dos_games.py` about line 655).
2. Promotion refuses a title that already has a calibration (`dos_gameplay.py` about line 199), and 9 of the 10 already have one.
3. The host case needs a frame from a second guest (`lan_runner.py`).
4. The DOOM-family host waits in text mode, before the point where the recipe sends input.
5. `host_input`/`join_input` are key-only, but the asymmetric titles need timed waits to open their menus.

Duke Nukem 3D, Shadow Warrior and Terminal Velocity also lack the `COMMIT.DAT` their network setup needs. The validation document lists each title's host and join command, taken from the documents shipped with the games.

## Scope

1. **Extend `dos_calibrate.py` / `dos_gameplay.py` / `dos_games.py`** with an IPX role calibration:
   - exploration runs the two-guest LAN pair through the existing `lan_runner` (one isolated segment, the existing caps);
   - per-role step files are promoted separately from the single-player calibration;
   - role inputs may contain timed waits, using the same grammar as single-player phases;
   - the host case reaches its "waiting for players" or game-start state, and the join reaches the shared game.
2. **Generate the missing `COMMIT.DAT`** network setup files from the pinned shareware documents' formats. They are written into the guest at staging time, never into the canonical image.
3. **Keep** single-player step identity, promotion rules and acceptance unchanged for existing titles. The runner's concurrency and memory caps apply: two guests count as two slots.
4. **Tests** (`nice -n 19`, focused): host tests for:
   - role grammar, validation and promotion separation;
   - `COMMIT.DAT` generation against the documented format;
   - the acceptance case expansion for host and join;
   - `test_dos_calibrate` and `test_dos_games20`.

## Rules

Those of `launch-codex.sh`. No QEMU: the lead runs the IPX explorations, two guests at a time. The report goes to `build/codex/fx-ipxcal-report.md`.
