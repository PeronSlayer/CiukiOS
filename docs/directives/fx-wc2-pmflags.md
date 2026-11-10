# fx-wc2-pmflags: Warcraft II's real cost: protected-mode flag exits and Sound Blaster/OPL port polling

- **Written:** 2026-11-10 17:08 by the lead.
- **Base:** `wt/beta-img34it` plus `wt/fx-wc2-ems` (worktree `../CiukiOS-wt-fx-wc2-pmflags`).
- **Evidence from fx-wc2-ems** (`build/codex/fx-wc2-ems.md`): a 30 s replay of the Warcraft II demo on the
  production VM code with the T23 time model shows no INT 67h call during play.
  - The modelled time goes to protected-mode flag exits (7.1 s of 21.1 s) and to Sound Blaster/OPL port
    polls.
  - Every lean exit was refused with `reason=state`, possibly a runner artifact; verify this first.
  - The extender is DOS/4GW Pro 1.97 under the CiukiOS DPMI host.

## What to do

1. **Measure and classify the flag exits:**
   - which instructions cause them (CLI, STI, PUSHF, POPF, IRET, INT n);
   - how Windows 9x VMM and DOSBox handle each one for a 32-bit DPMI client;
   - whether the Pentium III's VME/PVI applies in protected mode. It does not: PVI only virtualises
     CLI/STI at CPL 3, so check the IOPL policy for the DPMI client.
   - Record the sources.
2. **Fix the class** following Windows 9x: run the DPMI client with the IOPL the VMM uses for 32-bit
   clients, so CLI/STI/PUSHF/POPF do not trap. Virtualise IF where needed without a full exit, keeping the
   interrupt-delivery guarantees (pending IRQ delivery when IF becomes 1).
3. **Port polling:** the Sound Blaster DSP status and the OPL status/timer reads in a tight loop. Answer
   them on the lean path, or with a polling-detection back-off as DOSBox and Windows 98 VxDs do, so a
   polling loop does not cost a full exit per read.
4. **Explain the `reason=state` lean refusals:** fix them if real, or document them as a runner artifact.
5. **Host tests:**
   - the Warcraft II replay shows the exit cost reduced, with a bound;
   - interrupt delivery and IF semantics are preserved: `--dosvm` green, plus the DPMI conformance and
     extender suites (`run_dos_extenders.sh` after `run_unified_file.sh`);
   - Doom, Duke3D and Keen replays are not regressed.
6. No QEMU, no image builds, no commits, no helper agents. Report `build/codex/fx-wc2-pmflags.md`, with the
   log lines the next T23 run should print.
