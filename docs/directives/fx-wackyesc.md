# fx-wackyesc: Wacky Wheels sometimes ignores Esc during a race

- **Written:** 2026-11-04 01:05 by the lead. Implementer: Codex `gpt-6.1-sol`, effort `xhigh`.
- **Worktree:** `/home/peronslayer/Desktop/CiukiOS-wt-fx-wackyesc`, branch `wt/fx-wackyesc` from `wt/fx-gamecal` (`733896b12`).

## Evidence

From `docs/validation/fx-gamecal.md`, section "Open item: the in-race Esc", and the fx-gamecal report:
- **Failing run `2498ee3c`:** the first `esc`, at race time 00:11.3, was ignored. The kbd record shows the make and break delivered and read (`[dosvm] kbd … in60=2 … data=81 … paced=1`), but the menu never opened, and the route then fell out of step.
- **Passing runs `b11511d7` and `421d7668`:** the same `esc` opened the menu.
- **Game speed:** the race runs at about one third of real time under TCG.

Serial copies of the pruned runs, read-only, are in `/tmp/claude-1000/-home-peronslayer-Desktop-CiukiOS/88756c13-25ec-415c-b3bb-f5ae18059100/scratchpad/keep`, if present; otherwise the lines quoted in the validation document are the evidence.

fx-keyhold (`src/kernel/vm/dosvm_kbd.c`, `DOSVM_KBD_HOLD_US`, `tests/host/dosvm_keyhold_test.inc`) already holds a make before its break for a span of guest time. The Esc is still lost here, so the hold does not cover this game's input path.

The owner requires all twenty DOS titles to work every time.

## Scope

1. **Find how Wacky Wheels reads Esc during a race**, by disassembling the pinned shareware executable (archive under `third_party/games/wacky-shareware`, members pinned in `tests/dos-titles/games20.json`). Candidates:
   - its own INT 9 handler, and how it builds its key table;
   - a BIOS keyboard-buffer read (INT 16h) checked once every N frames;
   - port 60h polling;
   - a check that only runs at certain race phases.

   Establish why a make, held for `DOSVM_KBD_HOLD_US` of guest time and then broken, can be missed. Candidates:
   - the hold is measured against a clock the game does not run on;
   - the game checks less often than the hold;
   - it needs the key down across two samples;
   - the INT 9 chain drops it.
2. **Fix it in the CiukiOS keyboard emulation**, with the general rule as on real hardware: a human key press stays down long enough for any reasonable poller. Never add a title-specific hack. Keep fx-keyhold's guarantees: no lengthened press beyond human range, no auto-repeat of a paced key, and the existing tests.
3. **Audit** the other nineteen titles' input paths for the same class.
4. **Tests** (`nice -n 19`, focused):
   - a host model of the game's actual polling scheme, failing before the fix;
   - `tests/host/dosvm_keyhold_test.inc` and the dosvm keyboard group.

## Rules

Those of `launch-codex.sh`. The report goes to `build/codex/fx-wackyesc-report.md`. The lead reruns `acc-dos-wacky`.
