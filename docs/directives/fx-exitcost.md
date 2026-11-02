# fx-exitcost: a DOS VM exit costs 10–70 µs on the T23 (DOS games slow)

- **Written:** 2026-11-01 22:27 by the lead. Implementer: a Claude agent (Opus), because Codex is out of usage until 4 November.
- **Worktree:** `/home/peronslayer/Desktop/CiukiOS-wt-fx-exitcost`, branch `wt/fx-exitcost` from `wt/beta-img9` (`124cae4fe`).

## Evidence (T23 trial of beta-img9, `93d20d3f`)

The owner reports that Duke Nukem 3D and DOS games are still slow after fx-fsload and fx-port61. Duke Nukem 3D (`gen=6957`) reports these `vm_perf_cost` figures per 5 s window:

| Cause | Exits | Time | Per exit |
| --- | --- | --- | --- |
| `io` | 49146 | 494 ms | about 10 µs |
| `rm_int` | 3800 | 278 ms | about 73 µs |
| `timer` | 2814 | 175 ms | about 62 µs |
| `switch` | 5054 | 146 ms | about 29 µs |
| `rm_iret` | 3333 | 79 ms | about 24 µs |
| `pm_int` | 2202 | 88 ms | about 40 µs |
| `rm_pushf` | 1370 | 32 ms | about 23 µs |

Almost all of the `io` time is OPL ports 220h and 222h: about 45k exits and 440 ms per 5 s. The guest share is 34–61 % and the monitor share 14–39 %, with about 1.3 s of every 5 s off CPU. DOS Quake (`gen=58564`) has a guest share of 20 % and a monitor share of 57–59 %.

On the host, the OPL handler costs about 65–72 ns (fx-fsload report). Almost all of the per-exit cost is therefore the exit and entry path on the Pentium III, not the device model. A trapped `PUSHF` costs 23 µs, where a P-III trap round trip should be about 1–2 µs.

The private log is read in place: `legacy/local/physical/93d20d3f/disk/LOGS/BOOT.LOG`. Use `/usr/bin/grep -a`.

## Scope

1. **Find what each exit does between the guest fault and the return to the guest.**
   - Walk the V86 and DPMI exit path in `src/kernel/vm` and the arch trap entry and exit.
   - Look for per-exit work that scales badly on a Pentium III:
     - CR3 reloads or TLB flushes;
     - FPU or SSE save and restore (`fxsave` or `fnsave` on every exit);
     - locks or atomics;
     - `rdtsc`/`rdmsr`/`wrmsr`;
     - perf-counter bookkeeping;
     - PIC or APIC accesses;
     - scheduler checks or preemption points;
     - logging;
     - repeated validation of the guest state;
     - `memcpy` of large frames.
   - Measure each candidate on the host, and estimate it on the P-III with the cycle costs from the Intel P6 optimization manual and Agner Fog's tables.
2. **Cut the per-exit fixed cost in the class:**
   - V86 GP for I/O, INT, IRET, PUSHF and POPF;
   - DPMI PM exits;
   - timer and host-IRQ delivery.

   Target a few µs per simple exit on the P-III. Typical fixes are a lazy FPU switch and no CR3 reload when the VM's own address space stays current. Keep correctness and the security model: the guest must never see host state.
3. **Add a fast path for the hottest simple exits** if the general path stays heavy: the OPL register and status ports, PIC EOI, and the PIT reads. Win9x VxDs handle these without a full VM switch.
4. **Add per-phase exit timing records** (entry, dispatch, handler, return) to the existing `vm_perf_*` window, so that the next T23 trial shows the remaining cost.
5. **Tests** (`nice -n 19`), with numbers before and after from `tests/host/dosvm_exit_bench.c` and any new benchmark:
   - `scripts/test/host_kernel_tests.sh`, including `--dosvm`;
   - `v86_test`;
   - H57 `--deice`;
   - `run_dos_memory.sh`;
   - the DOS extender tests;
   - `tests/host/dos` discover.

## Rules

- Never commit or stage. No QEMU, `systemd-run` or image builds.
- Write the report to `build/codex/fx-exitcost-report.md` and the validation record to `docs/validation/fx-exitcost.md`.
