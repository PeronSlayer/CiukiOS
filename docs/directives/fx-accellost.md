# fx-accellost: a refused accelerator stop leaves the desktop unaccelerated, with a frozen hardware cursor, for the rest of the session

- **Written:** 2026-10-30 19:41 by the lead. Implementer: a Claude agent (Opus), because Codex is out of usage until 4 November. **Blocks the next real-hardware image.**
- **Worktree:** `/home/peronslayer/Desktop/CiukiOS-wt-fx-accellost`, branch `wt/fx-accellost`, created from `wt/fx-war2fs`. That branch is the Beta line plus fx-war2fs: the accelerator stop keeps its errno, and the Savage stop proves idle before the 3D owner checks it.

## Evidence

The owner tried the Beta image `bfb587cd` (hardware image `74f361b1`) on the real-hardware SuperSavage IX/C laptop. The PCI ID is `5333:8c2e`, revision 5; the mode is 1024x768x32, pitch 4096.

The serial capture is `legacy/local/physical/74f361b1/serial.log`. It is private: read it in place and never copy it into tracked files. Line numbers below refer to it.

**What the owner reported.**
- The desktop is slow throughout.
- A copy of the mouse cursor stays fixed on the screen while the mouse moves.
- The Quake III Demo setup buttons respond very slowly.

**What the capture shows, in order.**

1. **Boot 3D probe (line 403).** `[3d] probe result=blocked reason=budget_phase error=-110`. The prepare phase's preflight took 500,424 µs during boot.
2. **First DOS full screen (lines 946–1195).** It enters through `provider=firmware-video` (13h) and returns cleanly on the hotkey. Desktop acceleration is intact afterwards (line 1353: `caps=3 vram_rows=1280 pointer=hw`).
3. **Runtime 3D probe (lines 1347–1358).** It runs after boot completes, while the desktop uses the 2D engine: a desktop accel record is interleaved at line 1353. Phase `minimum` fails after 2 ms: `result=failed reason=engine_probe error=-5 hardware=0 phase=1 status=07e00000 marker=retained`.
4. **Warcraft II full screen, refused twice (lines 1552 and 1616).** `fullscreen_step=desktop-revoke result=0` is followed by `fullscreen=0 continuation=windowed error=-5`. fx-war2fs identified this as the accelerator stop failing in `fbdev_change_begin()`. That branch adds the substep diagnostics; the inner hardware cause is not yet known.
5. **No acceleration for the rest of the session (from line 2021).** All 125 later `[desktop] accel` records read `caps=0 vram_rows=0 pointer=sw`. The desktop composes without the 2D engine and draws a software pointer.
   - The fixed cursor copy the owner saw is consistent with the hardware cursor sprite left enabled at its last position.
6. **Desktop watchdog.** There are 5,217 `[desktop] stall stage=shell` records:
   - 5,180 of them are `wait=shell input_pending=0 work_pending=0`. The main loop spends more than 500 ms between `desktop_stage(STALL_SHELL)` at `apps/desktop/desktop.c:3734` and the next `desktop_wait` label.
   - 31 are `wait=mixer-poll` at the loop top.
   - The 2 s CPU windows meanwhile read about 77 % idle, `device_pm`≈125 and about 7,300 context switches per second.
   - `irqoff_section=registry_valid irqoff_max_us=4219 violations=69` is also recorded.

**Windows 98 model.** The display driver re-initialises its engine at every mode set. A DOS full-screen refusal returns the session to the window with the driver intact. The software (DIB engine) fallback applies only when the driver itself fails to initialise, and the hardware cursor is hidden whenever the driver stops owning the pointer.

## Scope

1. **Pointer ownership.** Whenever the hardware pointer is abandoned, the adapter's hardware cursor must be disabled before the software pointer draws. This covers acceleration loss, pointer fallback, a mode change, full-screen entry and return, and a 3D owner claim. For S3/Savage, use the cursor-enable bit the existing driver uses (CR45 bit 0 family); never invent register programming. The cursor is re-enabled when acceleration returns.
   - Audit every path that switches `pointer=hw` and `pointer=sw` in both directions.
2. **Recovery after a refused stop.**
   - Find from the code why `caps` became 0 and stayed there after the refused revoke: a quarantine, a failure latch, or an accelerator left stopped.
   - The desktop must get its acceleration back. When the window resumes, re-run the existing Savage 2D initialisation and BCI self-test, bounded and recorded. If they pass, restore `caps` and the hardware pointer.
   - A real hardware failure must still end in a recorded quarantine, never a silent permanent software path.
   - Measure how slow the software path is at 1024x768x32. If it is what makes Win32 dialog buttons respond slowly, report the figures.
3. **3D probe on the SuperSavage.**
   - **(a) Serialisation.** Verify that the runtime probe takes the shared engine lease from the desktop's 2D use and restores the 2D engine state it found, so a failed probe never breaks a later 2D stop.
   - **(b) Source comparison.** Compare the probe's `minimum` phase (the command sequence and the status/idle registers it waits on) with the upstream Linux DRM savage driver (`savage_bci.c`, `savage_state.c`), Mesa's savage DRI driver and the X.org savage driver's SuperSavage paths. Identify what differs for SuperSavage IX/C. Change only what a source supports; otherwise add the diagnostics that would identify it on the next trial.
   - **(c) Boot budget.** When the probe's own time budget expires during boot contention, it is deferred and retried once later, not recorded as a final failure.
4. **Desktop shell-stage stalls.**
   - Label every call between `desktop_stage(STALL_SHELL)` and `desktop_wait("mixer-result")`: `lowres_service()` and the once-a-second power status, events, query and policy calls. The watchdog will then name the call that blocks.
   - Determine on the host which of them can block or run long, and why an idle loop spends more than 500 ms there.
   - Fix the cause. A call that can block in firmware or the EC moves off the input/compositor thread, like the other desktop workers.
5. **Tests.** Write host fixtures that fail before the fix and pass after:
   - a refused stop followed by acceleration recovery;
   - pointer fallback hiding the hardware cursor;
   - a failed 3D probe leaving 2D usable;
   - the labelled stall.

   Then run each of these, with `nice -n 19` and leak detection:
   - `tests/host/test_display_driver_model.py`;
   - `tests/host/test_display_modes.py`;
   - `tests/host/test_presenter_display.py`;
   - `tests/host/test_render3d.py`;
   - `tests/host/test_savage_family.py`;
   - `tests/host/desktop/test_desktop.py`;
   - `bash scripts/test/host_kernel_tests.sh --dosvm`;
   - `test_kernel_latency.py`.

## Rules

- Research before implementing (AGENTS.md), and record the sources in `docs/validation/fx-accellost.md`.
- Use the owner's driver pack read-only, and never invent register programming.
- Never commit or stage. No QEMU, `systemd-run` or image builds.
- Write the report to `build/codex/fx-accellost-report.md`. The lead verifies, merges, and checks on QEMU and on the hardware image.
