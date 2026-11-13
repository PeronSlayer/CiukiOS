# fx-war2lag: Warcraft II small lag spikes on the hardware

- **Lead:** Claude. **Implementer:** Codex gpt-6.1-sol. **Date:** 2026-11-13 09:25.
- **Owner trial 2026-11-13** on the real-hardware target (image img43, hardware image 7b994efd, build c6c49fba5). The owner's directive: improvements in stability and fluidity.
- **Evidence:** the full boot log of that trial, a private file that may be read in place but never copied into tracked files: `/home/peronslayer/Desktop/CiukiOS/legacy/local/physical/7b994efd/boot-log-0913.txt` (18,193 lines). It includes the self-test boot.
- **Driver method:** follow AGENTS.md "Driver method": trust the hardware as Windows 98 and Linux do, and copy working sequences (Linux/Mesa/X.Org, with file and version recorded). No pixel-exact oracle gates.
- **Rules:**
  - Work only in this worktree. Do not commit. Do not run QEMU or image builds.
  - Write host tests that fail on the old code.
  - Record sources and decisions in `docs/validation/fx-war2lag.md`.
  - Report in `build/codex/fx-war2lag.md`: findings with the log line numbers, changes, tests and results, and what the lead must check on hardware.
- **Deadline:** report by 2026-11-13 13:00 CET. The lead builds the next image right after and sends it to the hardware over SSH.

## Problem

The owner reports: "DOS games finally good! Only Warcraft 2 has some small lag spikes, improvable in my opinion".
- The Warcraft II session is in log lines 13682-15456: dosbox pid 25, VM generation 49903.
- Warcraft II runs under DOS/4GW at 640x480 SVGA.

## Task

1. From the `[dosvm] perf`, `perf_cost`, `perf_port`, `lean`, `clock`, `[cpu]`, `[sched]` and audio records of that session, find the spikes: periods where the VM's CPU share, exits or monitor costs jump, or where audio refills or other tasks preempt the VM.
2. Find the cause and fix it, for example:
   - an exit storm on an I/O port;
   - VESA bank or LFB switching;
   - DPMI or flag traps;
   - the timer catch-up;
   - another task preempting the foreground VM.
3. Compare with how Windows 98 runs a full-screen DOS/4GW game (VMM time slicing, foreground priority).
