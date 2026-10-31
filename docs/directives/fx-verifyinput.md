# fx-verifyinput: Start-menu keys are lost while the first DOS launch verifies the unified image

- **Written:** 2026-10-31 19:20 by the lead. Implementer: a Claude agent, because Codex is out of usage until 4 November.
- **Worktree:** `/home/peronslayer/Desktop/CiukiOS-wt-fx-verifyinput`, branch `wt/fx-verifyinput` from `wt/integ-beta`.

## Evidence

Two DOS calibration runs on Beta image `ee36794b` never launched their game: `bcf627bc` (Duke Nukem II, directory removed) and `0f667006` (Hocus Pocus). Both are under `/home/peronslayer/Desktop/CiukiOS-wt-dos-cal/build/test-runs/dos-calibration/`.

- **What the keys did.** The Start-menu keys (Ctrl+Esc, P, G, Enter, T, Enter) left the menu on Programs > StartUp (Empty).
- **What was slower.** In both runs the first-launch image verification was unusually slow:

  ```
  [dosvm] image verify result=verified source=hash bytes=54607872 ms=85183 blocks=834 pauses=833 error=0 sha256=a4e3a592...
  ```

  Normal runs show about 110–126 pauses and 57–61 s.
- **The reruns** passed.

So while the verifier yields once per block, desktop input is starved or misrouted. Key events reach the menu late, out of order or not at all, and the menu walks into the wrong submenu.

## Scope

1. **Find where the keys go during a verification** with 833 pauses: the input queue, the desktop's event loop and the Start-menu state machine. Compare with Windows 98, where keyboard input to the shell is never dropped while a background task reads the disk.
   - Check whether the verifier runs on the desktop's thread or blocks it (for example, the launch path waiting synchronously).
   - Check whether the desktop drops or reorders queued keys on a stall, and whether the menu acts on keys typed before it opened, with the type-ahead focus going to the wrong menu.
2. **Fix it.** The desktop must stay responsive and process every key in order while a verification or any other background disk work runs. The verifier must not hold a lock or the CPU in a way that starves the UI; check its pause policy.
3. **Tests.** Write a host test of the sequence: the verification is running and slow, and the Start-menu keys arrive. Every key must be applied in order and the menu must reach the right item. It must fail before and pass after. Then run, with `nice -n 19`:
   - `tests/host/desktop` (the desktop and Start-menu suites);
   - `test_kernel_latency.py`;
   - `bash scripts/test/host_kernel_tests.sh --dosvm`.

## Rules

- Never commit or stage. No QEMU, `systemd-run` or image builds.
- Write the report to `build/codex/fx-verifyinput-report.md`.
