# fx-bioquiet: after Bio Menace quits, the DOS window never settles

- **Written:** 2026-11-03 07:05 by the lead. Implementer: `fx-implementer` (Claude Opus), because Codex is out of usage until 4 November.
- **Worktree:** `/home/peronslayer/Desktop/CiukiOS-wt-fx-bioquiet`, branch `wt/fx-bioquiet` from `wt/beta-img14` (`4e90ffac8`).

## Evidence

The acc-t23 run on beta-img14 (std `967da7d1`) failed in run `f89dc35c`, case `acc-install-biomenace`. The run directory, read-only, is `/home/peronslayer/Desktop/CiukiOS-wt-beta-img14/build/test-runs/acc-t23/f89dc35c/`. It holds `result.json`, `serial.log`, `qmp.log` and `installer/` (PNG, log and txt per step).

**What failed.** Step `sound-setup-20` sends `y` to confirm Bio Menace's quit. Its settle is `idle`, 3 s, with a 300 s timeout, and it ended `unmatched` after 300 s. This happened even though everything else went right:
- the game returned to the `C:\GAME\BIOMEN>` prompt, in 640x400 text mode (`29-sound-setup-20.png`);
- the perf records of the VM show it waiting for input (`idle_28` > 0);
- the next steps show the prompt working and the installed files, with `CONFIG.BM1` written (`32-installed-return-3.png`).

The idle settle (`scripts/test/dos_calibrate.py`, `Settle.poll` / `quiet()`) needs two things: two idle perf records, and a screen that stays in one state, or toggles between two states, for 3 s. So the screen kept showing three or more distinct states, at one sample per second, for 300 s, at the DOS prompt. A blinking cursor alone gives two states.

**History.**
- The same case passed on beta-img12.
- img13's acceptance never reached it.
- The calibration was promoted on `bfb587cd`.

Commits since img12 that touch this path:
- `f685843e8` fx-swpresent: software present in bands of whole rows;
- `1f9d572ec` fx-oplpoll: OPL status-poll exit;
- `c6a8df59d`, `c2a51507c`, `545a2d887`, `e77bb9946`, `d29884bca`: not display related, but check them too.

## Scope

1. **Find what keeps the screen changing** after a DOS game leaves graphics mode for the text prompt. Candidates:
   - a present that is torn or shows a partial band, as caught by a QMP `screendump`;
   - a text-mode repaint that never stops (cursor, attribute or palette state left by the game's mode switch);
   - an emulated-display update loop driven by a timer the game left running;
   - a harness defect.

   Reproduce on the host where you can: the display, present and DOS text-renderer host tests. Use `serial.log` (`[console] [desktop] accel … frames= presents=` records) for the present rate after the quit.
2. **Fix the CiukiOS defect.**
   - **Torn frames:** a capture must never see a half-presented frame. Follow the fx-swpresent design: present atomically, or with a version or sequence guard, without bringing back its per-tile cost.
   - **Never-ending repaint:** a text prompt that does not change must cost zero presents, apart from the cursor blink.
   - **Harness defect:** say so with evidence before changing the harness. A changed harness rule needs the reasoning written in `docs/validation/fx-bioquiet.md`.
3. **Audit** the other DOS titles that return from graphics to a text prompt (the promoted calibrations in `tests/dos-titles/`) for the same class.
4. **Tests** (`nice -n 19`):
   - a host test reproducing the class: a graphics-to-text return, then a stable prompt with only the blink states;
   - the display / desktop / dosvm host suites;
   - `scripts/test/host_kernel_tests.sh`, if kernel files change.

## Rules

Those of the `fx-implementer` agent. The report goes to `build/codex/fx-bioquiet-report.md`. Do not run QEMU: the lead reruns `acc-install-biomenace`.
