# fx-war2b: Warcraft II misbehaves on the hardware after img44

- **Lead:** Claude.
- **Implementer:** Codex gpt-6.1-sol.
- **Date:** 2026-11-13 16:40.
- **Base:** wt/beta-img44, the build installed on the owner's trial machine as one update (identity 2d552371).
- **Evidence:** the live netlog of the owner's session on that build, `/home/peronslayer/Desktop/CiukiOS/build/lead-scratch/reports/q3lease-boot6.log`. It is private: read it in place and never copy it into tracked files.
- **Rules:**
  - follow AGENTS.md (driver method, research first, sources in docs/validation/fx-war2b.md);
  - add host tests that fail on the old code;
  - no commit, no QEMU, no image builds;
  - report in build/codex/fx-war2b.md, including what the lead must check on the hardware.
- **Deadline:** 19:00 CET.

## Problem

The owner reports, in Italian: "Warcraft 2 does strange things, I can't explain it". The other DOS games are perfect.

- The session is in the log at lines 2173-3382 (dosbox pid 29, VM generation 5388, window title Warcraft_II). The program returned normally (line 3284).
- The game is the Warcraft II demo, DOS/4GW, 640x480 SVGA. It runs in a window or full screen.
- img44 includes fx-war2lag (commit in wt/beta-img44). That change retires the INC of the counted DAC palette loop directly instead of decoding it (`src/kernel/vm/dosvm_vga.c` `dac_counted_run`).

## Task

1. Read that session's records: `[dosvm]` perf, vga and dac, fullscreen and mode changes, `[vm-audio]`, kbd and key, mouse, dpmi, and any fault or watchdog records.
2. Find what deviates from a correct run:
   - palette or graphics corruption from the new DAC fast path (flags, register choice, the ECX/EIP update, a palette written to the wrong index);
   - mode switches;
   - mouse or keyboard problems;
   - audio.
3. Fix the cause. If the fast path is at fault, prove it with a reference CPU comparison of the palette loop, as the existing dosvm VGA tests do.
