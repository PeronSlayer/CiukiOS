# fx-idle43: Idle load (system.idle) and unused 2D engine on the hardware

- **Lead:** Claude. **Implementer:** Codex gpt-6.1-sol. **Date:** 2026-11-13 09:25.
- **Owner trial 2026-11-13** on the real-hardware target (image img43, hardware image 7b994efd, build c6c49fba5). The owner's directive: improvements in stability and fluidity.
- **Evidence:** the full boot log of that trial, a private file that may be read in place but never copied into tracked files: `/home/peronslayer/Desktop/CiukiOS/legacy/local/physical/7b994efd/boot-log-0913.txt` (18,193 lines). It includes the self-test boot.
- **Driver method:** follow AGENTS.md "Driver method": trust the hardware as Windows 98 and Linux do, and copy working sequences (Linux/Mesa/X.Org, with file and version recorded). No pixel-exact oracle gates.
- **Rules:**
  - Work only in this worktree. Do not commit. Do not run QEMU or image builds.
  - Write host tests that fail on the old code.
  - Record sources and decisions in `docs/validation/fx-idle43.md`.
  - Report in `build/codex/fx-idle43.md`: findings with the log line numbers, changes, tests and results, and what the lead must check on hardware.
- **Deadline:** report by 2026-11-13 13:00 CET. The lead builds the next image right after and sends it to the hardware over SSH.

## Problem

The self-test of the trial boot fails two checks:
- `system.idle status=fail window_ms=10008 idle_pm=847 device_pm=57 irq_pm=9 normal_pm=87 switches_s=6154 log_bytes=36864 log_writes=9`;
- `display.2d_engine status=fail driver=s3savage kind=2 ready=1 native_used=0 ... native_ops=0 software_ops=0 state=none reason=unused`.

The owner asks for fluidity. An idle desktop doing 6,154 context switches per second and spending 87 per mille in normal tasks, with the 2D engine never used, is waste.

## Task

1. **Idle activity.** From the log's `[cpu]`, `[sched]` and `top=` records during idle periods, identify the tasks and timers that wake while the system is idle: desktop ticks, polling workers, audio idle, network, storage census, logging. Make them event-driven or coalesce them, as Windows 98's VMM and the desktop would.
2. **2D engine.** Find why the savage 2D engine reports `native_used=0` / `reason=unused` after its activation, and whether desktop blits and fills ever reach it. Fix it if it is a defect; if `unused` is the expected state for this check, fix the check.
3. Keep every change host-tested. Report the figures before and after where a host model exists.
