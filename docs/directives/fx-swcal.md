# fx-swcal: Shadow Warrior gameplay calibration robust to game speed

- **Written:** 2026-11-05 07:40 by the lead. Implementer: Codex `gpt-6.1-sol`, effort `high`.
- **Worktree:** `/home/peronslayer/Desktop/CiukiOS-wt-fx-swcal`, branch `wt/fx-swcal` from `wt/beta-img23`.
- **Evidence:** img23 exploration run (image of beta-img23), complete directory in the worktree at `build/codex/sw-img23/`. During the scripted 30-second play phase (`input-13-play-*`) an enemy reaches the player (health 100 → 62 at the quit ESC); the player then dies during the quit sequence (`screen-fail.ppm`: health 000, "Press SPACE to restart"), so the quit keys no longer reach the desktop. On img20 the same recipe passed; the img21-img23 DOS speed work (perfdos fast paths, dossched foreground priority, dosvga batching, keyboard pacing) makes the game advance more game time per wall-clock second, which is the intended product behaviour.

## Do

1. Confirm from the screenshots and serial records that the failure is the player's death, not lost or reordered keys (keyboard drop/flush counters, the ESC menu actually opening, the menu pausing the game).
2. If confirmed, change the Shadow Warrior gameplay recipe so it does not depend on game speed: a shorter play phase that still proves gameplay (movement and one attack, a gameplay screenshot), or an action that keeps the player safe, and a quit sequence that works from the game menu regardless of timing. Keep the evidence the case proves (gameplay reached, input works, clean return). Record the reason in the recipe and in `docs/validation/fx-swcal.md`.
3. Audit the other gameplay recipes for the same exposure (long unattended play phases near enemies: Duke Nukem 3D, Blood-like titles, Doom/Heretic/Hexen, Rise of the Triad, Descent) and harden any that share it.

## Rules

Those of `launch-codex.sh`. Host tests only (recipe validators, `tests/host/test_dos_games20.py`, `tests/host/test_dos_calibrate.py`). List the exact calibration commands the lead must run. Report in `build/codex/fx-swcal.md`.
