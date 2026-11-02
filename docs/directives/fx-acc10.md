# fx-acc10: acceptance failures on beta-img10 that are not DOS launch

- **Written:** 2026-11-02 08:00 by the lead. Implementers: two Claude agents (Opus), because Codex is out of usage until 4 November.
- **Worktrees:** both branch from `wt/beta-img11` (`bea1773dc`).
  - Part A: `/home/peronslayer/Desktop/CiukiOS-wt-fx-acc10a`, branch `wt/fx-acc10a`.
  - Part B: `/home/peronslayer/Desktop/CiukiOS-wt-fx-acc10b`, branch `wt/fx-acc10b`.

## Evidence

acc-t23 on beta-img10 (image `43cc51c9`) ran 4 runner slots. Its verdict is `BLOCKED: FAIL 19, NOT_RUN 14, PASS 29`.

The DOS launch failures (`step vm` / `dos2-vm` timeouts) are fx-menuhold: Start-menu type-ahead lost across a menu close. That fix is merged into beta-img11 and is out of scope here.

The items below also failed on beta-img9, so they are persistent. The run directories are under `/home/peronslayer/Desktop/CiukiOS-wt-beta-img10/build/test-runs/acc-t23/`. Each holds `serial.log`, `qmp.log`, `result.json` and the screens. Use `/usr/bin/grep -a`.

| Case | Run | Failure |
| --- | --- | --- |
| `acc-accounts` | `0d64560f` | step `guest-pw-done`: no `[accounts] manage op=password caller=1000 target=501 type=guest result=0` within 120 s |
| `acc-uninstall-win32` | `8c8c0301` | step `inst-exit`: `[win32] exit pid=10 code=00000002`. The installer (`ciuki-installer`) exits with 2 right after a `w32srv slow-rpc op=user_cleanup`; serial line 606. |
| `acc-quake3` | `61ad9735` | `acceptance checks failed: game, install`; screens `screen-14-q3-first-frames.ppm` and `screen-16-game-desktop.ppm` |
| `acc-install-keen4` | `3adb48f7` | host `[Errno 16] Device or resource busy` on `check-volume.raw`. A runner-side failure, also seen on img9 for cosmo and duke3d. |

The case definitions are in `tests/suites/acc-t23.json` and the runner is `scripts/test/acceptance.py`.

## Scope

**Part A: `acc-accounts` and `acc-uninstall-win32`.**
1. For each case, find from the serial log, the screens and the QMP key log whether the defect is in CiukiOS or in the case script.
   - For accounts: the Guest password path in the accounts service and the Control Panel accounts UI. Windows XP-class semantics apply (`project_user_security`, `docs/design/` user-security contract).
   - For uninstall-win32: why the installer returns 2. Read the installer source and the exit path. Check whether `user_cleanup` is relevant.
2. Fix the product defect. Change a case script only when the script is wrong against the documented behaviour, and say so.
3. Host tests: the accounts host suites, the installer and win32 host suites, `tests/host/desktop`.

**Part B: `acc-quake3` and `acc-install-keen4`.**
1. Find which checks of `install` and `game` failed and why: the screens, the serial log and the case checks.
   - Quake III on QEMU runs the software OpenGL; there is no Savage in QEMU.
   - Separate an installer defect, a game-start defect and a check that is too strict.
2. Find the runner's `check-volume.raw` EBUSY: which process holds the file, and whether it comes from a parallel slot or a QEMU still exiting. Fix it in the runner, under the test-architecture rules: no rebuilds, overlays deleted on pass.
3. Fix the product defect.
4. Host tests: the runner host tests (`tests/host` runner/acceptance tests, but **not** while a lead QEMU suite runs: they share the lock, so ask the lead or run only the tests that do not take the runner lock), the Win32/OpenGL host suites relevant to the fix.

## Rules

- Never commit or stage. No QEMU, `systemd-run` or image builds.
- Write the reports to `build/codex/fx-acc10a-report.md` and `build/codex/fx-acc10b-report.md`.
