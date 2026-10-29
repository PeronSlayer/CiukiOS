# fx-acc-round4: Warcraft II after a real full-screen switch, Quake III responsiveness

- **Written:** 2026-10-29 20:46 by the lead. Implementer: a Claude Opus agent (Codex is out of usage until 2026-11-04).
- **Worktree:** `/home/peronslayer/Desktop/CiukiOS-wt-fx-acc4`, branch `wt/fx-acc4` from `wt/integ11b` (`48c3ff2f8`).
- **Evidence:** acc-t23 on integration 11b round 3, image `89c2f278…`. Serial logs are in `/home/peronslayer/Desktop/CiukiOS-wt-integ11b/build/test-runs/acc-t23/<run>/`; read them, never modify them. `summary.txt` in that folder has the verdicts.
  - Run `e66ad0a4`: acc-dos-games.
  - Run `b5a0666e`: acc-quake3.

Round 3 fixed several things that change what this round sees:
- **3C3h:** the full-screen register readback no longer checks port 3C3h, so QEMU's standard VGA now enters a real full screen at mode 13h.
- **Scheduler:** a ready-list cycle froze the whole guest under Quake III's audio producer; that is fixed.
- **Logon:** the logon screen now retries a busy power request.

## A. Warcraft II (acc-dos-games, check war2)

- What happens:
  - the game's first graphics mode now enters full screen (`[dosvm] fullscreen=1 … mode=19`);
  - the case's fs-auto-return step returns to the window with the hotkey (`fullscreen_watchdog … reason=return-or-fault cause=hotkey`);
  - war2-graphics then waits 900 s for `[dosvm-window] video vm=… text=0` and never sees it.
- The only window video record is `width=640 height=400 text=1`, from before the switch.
- Determine whether:
  - the window really shows the game's graphics after the return and only the record is missing (the window adopts the mode it had from the full-screen session without logging it); or
  - the window stays in text or blank (a product defect in returning from full screen).
- Fix the product if it is a defect. Otherwise emit the record on a return to the window, as on a mode change.
- Wolfenstein 3D carries `known_failure` f3-29 for the old QEMU refusal. Check whether that still applies now that full screen works on QEMU, and update the case expectations (`tests/suites/acc-t23.json`) to the new behaviour. Keep the refusal path covered where QEMU still refuses.

## B. Quake III (acc-quake3)

1. **Installer:** "never not responding" fails with 87 `not-responding … cause=ping` lines for the VISE installer (pid 10).
   - Round 1 fixed a PONG queued behind the receive budget. Round 2 let pings bypass window-creation deferral.
   - Find which waits leave the installer's thread without retrieving messages for more than 5 s: storage, copy loops, MessageBox, the VISE extraction.
   - Fix the class so that a Win32 thread blocked in a long operation still answers the desktop's ping when Windows 98 would. Windows 98 marks a program "Not responding" only when it does not retrieve messages; research which VISE operations retrieve messages.
2. **Start menu launch:** game-start waits 180 s for `[win32] start … quake3.exe` after Start ▸ Programs ▸ Quake III Arena Demo ▸ Quake III Arena and times out; the Run fallback works. Find whether the keys land elsewhere (menu timing) or the shortcut launch is slow or refused, and fix the cause.
3. **Game:** 11 not-responding lines during the game (pid 16). Determine whether they are real; for example, the window thread is busy while the renderer holds the lease. Fix them, or reclassify if Windows 98 would not report them.

## Rules

- Never commit or stage. Never run QEMU, `systemd-run` or image builds.
- Run host tests sequentially with `nice -n 19`:
  - `tests.host.test_acceptance`;
  - the desktop and Win32 user32 modules;
  - `scripts/test/host_kernel_tests.sh` sections for dosvm, if you touch the kernel.
- Write the report to `build/codex/fx-acc4-report.md`. State, for each item, what the lead must verify on QEMU.
