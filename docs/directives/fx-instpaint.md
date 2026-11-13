# fx-instpaint: Quake III Demo installer: window drawing lag

- **Lead:** Claude. **Implementer:** Codex gpt-6.1-sol. **Date:** 2026-11-13 09:25.
- **Owner trial 2026-11-13** on the real-hardware target (image img43, hardware image 7b994efd, build c6c49fba5). The owner's directive: improvements in stability and fluidity.
- **Evidence:** the full boot log of that trial, a private file that may be read in place but never copied into tracked files: `/home/peronslayer/Desktop/CiukiOS/legacy/local/physical/7b994efd/boot-log-0913.txt` (18,193 lines). It includes the self-test boot.
- **Driver method:** follow AGENTS.md "Driver method": trust the hardware as Windows 98 and Linux do, and copy working sequences (Linux/Mesa/X.Org, with file and version recorded). No pixel-exact oracle gates.
- **Rules:**
  - Work only in this worktree. Do not commit. Do not run QEMU or image builds.
  - Write host tests that fail on the old code.
  - Record sources and decisions in `docs/validation/fx-instpaint.md`.
  - Report in `build/codex/fx-instpaint.md`: findings with the log line numbers, changes, tests and results, and what the lead must check on hardware.
- **Deadline:** report by 2026-11-13 13:00 CET. The lead builds the next image right after and sends it to the hardware over SSH.

## Problem

The owner reports: "the Quake III installer runs fast but still lags a bit when it draws the installer windows".
- The installer is `Q3ADemo.exe` (pid 18, log lines 3385-5600). It is a Win32 setup program; its windows include `Software_License_Agreement` (lines 3702-3723).

## Task

1. From the `[win32] activity`, `[user32]`, `[desktop]` (first-frame, present, damage, stall) and `[gdi]` records of that session, find where window painting is slow: per-window first frame, repaints, blits and present latency.
2. Fix the slow paths in user32, gdi32 or the desktop present pipeline, for example:
   - full-window repaints where a partial one is enough;
   - synchronous round trips per control;
   - software paths where the 2D engine could be used.
3. Keep the Win32 strict 31-unit gate and the USER and dialogs host tests green.
