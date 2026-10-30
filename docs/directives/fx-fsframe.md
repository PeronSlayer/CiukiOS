# fx-fsframe: a game that loads after its mode set keeps full screen

- **Written:** 2026-10-30 16:48 by the lead. Implementer: Codex `gpt-6.1-sol`, effort `high`. **Blocks acc-dos-duke2 and every title that loads data between its mode set and its first frame.**
- **Worktree:** `/home/peronslayer/Desktop/CiukiOS-wt-fx-fsframe`, branch `wt/fx-fsframe` from `wt/integ11b`.

## Evidence

Duke Nukem II's gameplay calibration ran on the Beta image `3a7c03d8…`, run `c23f9dff`; the serial excerpt is in `build/codex/evidence/`.
- **What happens.** `fullscreen_request mode=13` (0Dh, EGA) and `fullscreen=1`. The game then reads its data (NUKEM2.CMP) for more than 5 s before its first frame. Then `fullscreen_watchdog reason=first-frame-timeout` returns it to the window, `fullscreen=0 … cause=first-frame-timeout`.
- **After that.** The game runs and plays in the window, with digital sound and OPL, and never returns to full screen.
- **Where.** `src/kernel/vm/dosvm_fullscreen.c:395` arms `deadline_after_ms(5000)`. `:606` turns a missed first frame into a return with `fullscreen_error=-ETIMEDOUT`.

**Windows 98:** a full-screen DOS session stays full screen while the program loads. The display shows whatever the program left: black, or the last frame. Only the user (Alt+Enter, Alt+Tab, Ctrl+Esc) or the program itself leaves full screen. Our watchdog exists for a different reason: a full screen on real hardware that never shows anything and gives no way back. It must keep doing that job without punishing a slow loader.

## Scope

1. **Fire only on a full screen that is really dead.** The first-frame deadline must not fire while the guest makes progress: disk or IFS requests completing, the program reading files, timer/IRQ progress, CPU work in the guest. Fire when there is no frame **and** no guest progress for the existing progress window (15 s), or after a generous absolute bound for a guest that progresses but never draws. Pick the bound from measured loaders: Duke II, Quake, Descent, Terminal Velocity. Record it.
2. **Return automatically when the program shows it can draw.** If a timeout does return the session to the window, a later mode set or first frame by the same VM must let full screen resume, following the existing auto-fullscreen policy and the user's remembered Window choice. A user's Alt+Enter choice stays sticky as today.
3. **Keep the safety.** A dead full screen (no frame, no progress) still returns within the existing bounds, and the reasons (`first-frame-timeout`, `guest-progress-timeout`) stay in the records.
4. **Tests.**
   - A loader that sets mode 0Dh and 13h, reads files for 10–20 s of model time, then draws: stays full screen.
   - A dead guest: returns in bounds.
   - A timeout followed by a later first frame: resumes.
   - The Alt+Enter Window choice: stays windowed.
   - The existing fullscreen, T23 fullscreen-return and dosvm tests stay green.

## Rules

- Never commit or stage. No QEMU, `systemd-run` or image builds.
- Run sequentially with `nice -n 19` and leak detection:
  - `bash scripts/test/host_kernel_tests.sh --dosvm`;
  - `test_kernel_latency.py`;
  - the desktop DOS box tests.
- Write the report to `build/codex/fx-fsframe-report.md`.

## Merge note (2026-10-30 17:57, lead): scenario renumbering

Round 1 is committed (`a3acd5ef8`). Merging `wt/integ-beta` into `wt/fx-fsframe` (in progress in the worktree) conflicts in `tests/host/desktop/dosbox_loading_test.c` and `tests/host/desktop/test_desktop.py`. Integration 12's fx-dosmode already uses scenarios 42–44 (MS-DOS mode prompt, EXIT at the prompt, custom configuration).
- **The renumbering.** Resolve the markers by keeping integration 12's 42–44 unchanged and renumbering fx-fsframe's scenarios 42–46 to 45–49 everywhere: the C fixture's branches and `assert(scenario>=0 && scenario<=49)`, plus every Python caller and expected record.
- **Nothing lost.** Both sides' assertions survive.
- **Tests.** Run the desktop DOS Box loading tests and `tests/host/desktop/test_desktop.py` with `nice -n 19`.
- **Rules.** No commit or `git add`; the lead stages and commits the merge. Report in `build/codex/fx-fsframe-merge-report.md`.

**Lead decision on the absolute bound.** The provisional 120 s ceiling for a guest that progresses but never draws is accepted: Duke II, Quake, Descent and Terminal Velocity draw well within it, even on QEMU TCG with four guests. Revisit it only if a calibration or acceptance run shows a loader that exceeds it.
