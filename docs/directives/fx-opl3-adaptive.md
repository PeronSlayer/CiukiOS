# fx-opl3-adaptive: FM music exact when the CPU allows it, lighter only when a game needs the CPU

- **Written:** 2026-11-10 14:55 by the lead.
- **Base:** `wt/beta-img34it` (worktree `../CiukiOS-wt-fx-opl3-adaptive`).
- **Owner decision 2026-11-10:** "Leggera, automatica".
  - Keep the exact OPL3 emulation while the CPU allows it.
  - Switch to a lighter synthesis only while a game needs the CPU.
  - Return to exact synthesis when the load drops.
  - Target: about half the cost in the heavy moments.
- **Evidence:** on the T23 (AC'97, no FM chip), the software OPL3 costs about 8.5 % of the CPU
  continuously in Duke3D (audio refill). Doom and Warcraft II use the same path.

## What to do

1. Measure the current OPL3 emulator cost per output frame and per active voice on the host, with a
   T23 cost model.
2. Research the established lighter methods and record them (sources and versions). Candidates:
   DOSBox's `compat`/`fast` OPL cores versus Nuked OPL3, skipping silent operators, computing the
   envelope at a lower rate, shared sine tables, and rendering at a lower internal rate with
   interpolation.
3. Implement the adaptive policy:
   - Measure CPU headroom with the scheduler's existing per-task accounting, or with the audio
     refill margin.
   - Use hysteresis so the mode does not flap.
   - Make transitions click-free.
   - Log every mode change (`[audio] opl mode=exact|light reason=... cpu=...`).
4. Host tests:
   - the exact mode reproduces the current output bit for bit;
   - the light mode stays within a documented tolerance against exact;
   - switching modes is glitch-free;
   - the cost of the light mode is at most about 50 % of exact in the model;
   - the existing audio suites stay green.
5. No QEMU, no image builds, no commits, no helper agents. Report `build/codex/fx-opl3-adaptive.md`.
