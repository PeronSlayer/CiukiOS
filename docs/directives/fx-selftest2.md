# fx-selftest2: the real-hardware self-test checks the basics a working OS must keep

- **Written:** 2026-10-30 22:30 by the lead. Implementer: a Claude agent (Opus), because Codex is out of usage until 4 November.
- **Worktree:** `/home/peronslayer/Desktop/CiukiOS-wt-fx-selftest2`, branch `wt/fx-selftest2` from `wt/fx-accellost`. That branch is the Beta line plus fx-accellost: Savage stop reset, acceleration recovery and `state_unreadable`.

## Why

The owner's requirement, recorded 2026-10-30 22:15: the 1.0 Beta must be on par with a fully working OS.

The real-hardware trial of image `bfb587cd` showed basic regressions that QEMU cannot see:
- the desktop lost 2D acceleration for the whole session, and a frozen hardware cursor stayed on screen;
- every full-screen and Win32 mode set failed after the Savage 3D probe failed;
- small reads of a 46 MB file took 160–340 ms each, because each walked the whole FAT chain;
- the idle CPU carried a constant 12.5 % of device work, mostly the boot-log writer.

The owner found all of this by hand. The unattended self-test (`fx-selftest`: `src/kernel/core/selftest_checks.c`, `src/kernel/probes/selftest.c`, `scripts/test/selftest_report.py`) must find this class by itself and report it as FAIL with figures.

## Scope

Add these checks to the self-test sequence. Each one is bounded in time and prints PASS, FAIL or SKIP with its figures, using the existing report format and parser.

1. **Acceleration survives the hardware paths.** The order matters:
   - Run after the existing forced Savage 3D qualification, after the DOS full-screen enter and leave (13h and 101h), and after a Win32-style mode set and restore (1024x768x32 through the same display path as a Win32 display lease).
   - Check that the desktop's 2D acceleration is active again (the capabilities the desktop reports, the `vram_rows` cache and the hardware pointer), and that no accelerator stop or mode set failed during the run.
   - If acceleration was abandoned or quarantined, report FAIL with the recorded reason. That includes fx-accellost's `state_unreadable` register and value, `stop_reset` and the recovery attempts.
2. **Pointer integrity.** When the pointer is software, the adapter's hardware cursor must be disabled. Read back the driver's cursor-enable state through the existing driver interface, never by new register guessing.
3. **Desktop frame time.**
   - Drive a bounded scripted repaint: a full-screen damage of the desktop, and a window move across it.
   - Report the composite and present microseconds per frame from the desktop's existing accel counters.
   - FAIL above a threshold you justify from the healthy figures in the trial (about 4 ms per frame composite with acceleration). The threshold must clearly separate the software path (about 200 ms per full frame).
4. **Large-file read cost.**
   - Use the largest file shipped in the image, or a temporary file the self-test creates and deletes in its own log directory.
   - Do 48 open, seek, small read and close cycles near its end, through the native path and through the DOS file path when a DOS VM is part of the run.
   - Report the maximum chain steps and milliseconds per read. FAIL when a reopen walks more than the fx-chainwalk bounds.
5. **Idle cost.**
   - With the desktop idle for 10 s, report idle, device, interrupt and normal per mille, and context switches per second, from the scheduler's existing window records.
   - Report the boot-log bytes written in that window.
   - FAIL thresholds must be justified (the trial measured 77 % idle, 12.5 % device and about 7,300 switches per second).
6. **Summary.** The final notice keeps the existing form and counts these checks, so a regression in any basic is visible on screen and in `\System\LOGS\SELFTEST.LOG`.

## Rules

- Research and record your choices in `docs/validation/fx-selftest2.md`.
- No check writes outside the self-test's log directory and its own temporary file, changes saved settings or powers off.
- Every check is skipped cleanly when its device is absent.
- Host tests: extend the existing self-test sequencing, report and parser tests so they cover the new checks, their thresholds and their skip behaviour. The display and desktop host suites must stay green.
- Never commit or stage. No QEMU, `systemd-run` or image builds.
- Write the report to `build/codex/fx-selftest2-report.md`. The lead runs it on QEMU and includes it in the next real-hardware image.
