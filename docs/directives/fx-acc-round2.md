# fx-acc-round2: acc-t23 failures on integration 11 (image 7d71f0d5)

- **Written:** 2026-10-29 14:17 by the lead. Implementer: Codex `gpt-6.1-sol`, effort `high`.
- **Base:** each part's worktree is branched from `wt/integ11`. That branch has the round-1 fixes: AutoPlay, the Safe Mode ordering, the startup registry RPCs, the serial-cap limits, stdio inheritance and forced DOS cleanup, the hung-window drain, and the `acc-selftest` case.
- **Evidence:** the acceptance run of 2026-10-29 on image `7d71f0d5dd8c…`. Each case directory is `/home/peronslayer/Desktop/CiukiOS-wt-integ11/build/test-runs/acc-t23/<run>/`, with `serial.log`, `result.json`, `qmp.log` and screens; the summary is `summary.txt` in the same folder. The case definitions are in `tests/suites/acc-t23.json` and `scripts/test/acceptance*.py`.
- **Progress since round 1:**
  - `acc-dos-games` now passes;
  - CD AutoPlay works on the first disc;
  - every remaining failure stops later than before.

Each part below is its own worktree and queue entry, all from `wt/integ11`:

| Part | Worktree id | Report |
|---|---|---|
| A | `fx-acc2-q3` | `build/codex/fx-acc2-q3-report.md` |
| B | `fx-acc2-safe` | `build/codex/fx-acc2-safe-report.md` |
| C | `fx-acc2-cpl` | `build/codex/fx-acc2-cpl-report.md` |
| D | `fx-acc2-selftest` | `build/codex/fx-acc2-selftest-report.md` |
| E | `fx-acc2-cd` | `build/codex/fx-acc2-cd-report.md` |

For each part:
1. Prove the cause from the serial evidence and with a host test on the production path.
2. Fix the product, not the predicate. A predicate changes only when the product's behaviour is right by the Windows 98/XP model; justify it with sources and keep `tests/host/test_acceptance.py` green.
3. Run the affected host suites sequentially with `nice -n 19`.

## A. Quake III (run `7726b439`)

- **Install and disk checks fail.** The installer exits normally, but `installer-not-responding` is still 192 lines. Round 1 (fx-acc-q3hung) fixed one false positive: a PONG queued behind the 16-packet receive budget. Find the remaining cause in the serial evidence (ping serials, the installer's message pumping during file copies, the desktop's heartbeat). Then explain the `disk` check failure.
- **Game start step.** `game-start` times out waiting for `[win32] start … quake3.exe`. Meanwhile the game did run: there is a first frame from pid 16 at 1462 ms and a normal exit. Find what the Start menu shortcut launches, which may be a different executable name or path, and whether the predicate or the shortcut is wrong by the installer's real behaviour.

## B. Safe Mode restart (run `5e363ccb`)

Step `s1-power` fails with "unexpected guest reset". The Safe Mode desktop now receives Restart; find whether the guest resets before the records the step waits for (the storage flush, the session end, the shutdown records). If it does, fix the order so the system finishes its shutdown work before the reset, as Windows does. If the predicate expects a record that Restart does not produce by design, show it.

## C. Control Panel launch in the accounts case (run `d63b25c1`)

Step `cp1-window` times out after 120 s waiting for `[user N] [desktop] launch name=control pid=… error=0`. Find whether the launch fails (with an error code), is refused by the session or security policy for the logged-on administrator, or is too slow on the qemu-t23 profile. Then fix it.

## D. Self-test (run `29674d44`)

The case stops on a "forbidden serial line": a `CIUKI_TEST … probe=vm-window event=DATA group=admission …` record during the self-test boot. Decide from `docs/design/self-test.md` whether the self-test legitimately runs the DOS window admission check and emits that record. If it does, the forbidden-line rule of the new case is wrong for it, so narrow the rule to what it was meant to catch. If it does not, the record leaks from a test probe into a normal self-test boot, and that is the bug to fix.

## E. Second CD AutoPlay (run `e8ea717e`)

The standard CD now runs AutoPlay. The volume-sequence-0 disc times out at `cd-vs0-autoplay`. Find whether the media change after the first eject reaches the AutoPlay worker. The round-1 first-frame deferral, the probe state reset after eject and the second medium's volume descriptors are the candidates.

## Rules

- Never commit or stage. Never run QEMU, `systemd-run` or image builds; the lead reruns the cases.
