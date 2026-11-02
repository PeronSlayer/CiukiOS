# fx-oplpoll: OPL status-poll delay loops cost one VM exit per read (Duke Nukem 3D slow)

- **Written:** 2026-11-02 11:40 by the lead. Implementer: `fx-implementer` (Claude Opus), because Codex is out of usage until 4 November.
- **Worktree:** `/home/peronslayer/Desktop/CiukiOS-wt-fx-oplpoll`, branch `wt/fx-oplpoll` from `wt/beta-img12` (`0239cb99e`).

## Evidence

On the beta-img9 T23 trial (`93d20d3f`, `vm_perf_cost`), Duke Nukem 3D spent about 45k exits and 440 ms per 5 s window on OPL ports 220h and 222h.

fx-exitcost (`docs/validation/fx-exitcost.md`, "Open") counted 33 status reads per OPL register write:
- 6 reads after the index write;
- 27 reads after the data write.

These are the AdLib-documented delay loops, about 3.3 µs after the index and 23 µs after the data. A recognizer that retires such a loop in one exit would remove about 94 % of these exits.

fx-exitcost added a trap-entry fast path for OPL ports and img10 grouped the hot `dosvm` fields, but each read still costs a full exit. fx-tlb (in img11) lowers the per-exit cost; it does not change the count.

The private log is read in place: `legacy/local/physical/93d20d3f/disk/LOGS/BOOT.LOG`. Use `/usr/bin/grep -a`.

## Scope

1. **Find the real loops.** Use the installed trees under `build/downloads/dos-titles/*-installed`: Duke Nukem 3D, Rise of the Triad, Blake Stone, Wolfenstein 3D, Commander Keen, Bio Menace and the DOOM/Heretic/Hexen DMX library.
   - Find the OPL write routines with `ndisasm` and the host DOS harness.
   - The usual shapes are `IN AL,DX` repeated N times, `IN AL,DX` / `LOOP`, and `IN AL,DX` / `DEC CX` / `JNZ`, in real mode, V86 and 32-bit PM (DOS/4GW).
   - Never copy game bytes into tracked files. Tests use synthetic code with the same instruction shapes.
2. **Retire a recognized status-read sequence in one exit.**
   - At the trapped `IN` on an OPL status port (388h/389h and the SB base +0/+2/+8), decode the following instructions under the existing guest-memory access rules. If they are a bounded pure delay (no other side effects than registers and flags), emulate the whole sequence.
   - The guest-visible state must be exactly what step-by-step execution gives:
     - registers;
     - flags;
     - the OPL status bits (timer flags, IRQ bit), which follow the existing OPL timer model at the emulated elapsed time;
     - EIP.
   - The elapsed guest time follows the ISA cycle cost the existing model charges per read. Never end a delay early, as the fx-port61 rule requires.
   - Anything unrecognized, a page boundary, a breakpoint, TF set or the fx-tfleak tracker active falls back to the ordinary path.
   - Cite the Win9x behaviour (VxD port traps take every access) and justify the deviation in `docs/validation/fx-oplpoll.md`.
3. **Measure** on the host with `dosvm_exit_bench` and the DOSX Duke Nukem 3D run: exits per OPL register write and the time per write, before and after. Extend the `vm_perf_*` records so that the next T23 trial shows the recognized loops (count and instructions retired).
4. **Tests** (`nice -n 19`):
   - `scripts/test/host_kernel_tests.sh` (full, including DOSX and DOSMEM);
   - `--dosvm`;
   - `v86_test`;
   - the audio group;
   - H57 `--deice`;
   - a new test with synthetic loops of each shape, with flag and timer edge cases.

## Rules

Those of the `fx-implementer` agent. The report goes to `build/codex/fx-oplpoll-report.md`.
