# fx-q1track: DOS Quake keeps the DPMI return tracker armed for the whole game

- **Written:** 2026-11-02 01:29 by the lead. Implementer: a Claude agent (Opus), because Codex is out of usage until 4 November.
- **Worktree:** `/home/peronslayer/Desktop/CiukiOS-wt-fx-q1track`, branch `wt/fx-q1track` from `wt/beta-img10` (`676a7b47d`).

## Evidence

In the T23 trial of beta-img9 (`93d20d3f`), DOS Quake (`gen=58564`) ran with a guest share of 20 % and a monitor share of 57–59 %.

fx-exitcost (`docs/validation/fx-exitcost.md`, "Open") found that the DPMI return tracker stays armed for the whole game:
- there are 27,793 debug exits per 5 s;
- the lean and fast exit paths never apply.

The private log is read in place: `legacy/local/physical/93d20d3f/disk/LOGS/BOOT.LOG`, from line 8254 (`vm_perf_tracker`, `vm_perf_exits`, `vm_perf_cost`). Use `/usr/bin/grep -a`.

## Scope

1. **Find why the tracker stays armed for Quake.**
   - Quake uses CWSDPMI.
   - Find which return the tracker waits for and why it never retires: a reflected interrupt that never IRETs through the expected frame, a nested PM/RM switch, or the timer hook.
   - Read the tracker design (`dpmi_dispatch.c`, `dpmi_internal.h`, fx-tfleak and fx-raptorkbd notes) and the DPMI 0.9 specification.
   - Record the result in `docs/validation/fx-q1track.md`.
2. **Retire the tracker at the right point, or replace the single-step tracking with a cheaper mechanism for this case:** a breakpoint at the return address, or a monitor-owned return stub. Do not change the fx-tfleak trap-flag guarantees.
3. **Audit the class.** Check which other DPMI titles in the catalog keep the tracker armed. The host extender tests (`run_dos_extenders.sh`) and `tests/host/dos/quakeopen.py` and `pakread.py` are the models.
4. **Tests** (`nice -n 19`), all green:
   - `scripts/test/host_kernel_tests.sh --dosvm`;
   - the DOS extender tests;
   - H57 `--deice`;
   - `tests/host/dos` discover.

   Report the debug-exit counts, before and after, from a host replay.

## Rules

- Never commit or stage. No QEMU, `systemd-run` or image builds.
- Write the report to `build/codex/fx-q1track-report.md`.
