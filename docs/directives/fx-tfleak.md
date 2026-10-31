# fx-tfleak: a host single-step reaches a 32-bit DPMI client as its own #DB (Duke Nukem 3D)

- **Written:** 2026-10-31 10:30 by the lead. Implementer: a Claude agent (Opus), because Codex is out of usage until 4 November.
- **Worktree:** `/home/peronslayer/Desktop/CiukiOS-wt-fx-tfleak`, branch `wt/fx-tfleak` from `wt/integ-beta`.

## Evidence

The evidence is Duke Nukem 3D pair run 1 `5dd86ddd` on Beta image `847d5a3b`, under `/home/peronslayer/Desktop/CiukiOS-wt-dos-cal/build/test-runs/dos-calibration/`. The game exits mid-level:

```
[dpmi] exception vm=1 client=1 n=01 error=00000000 cs=01f7 eip=0027624c ss=01ff esp=004b43e4 depth=0 irq=-1 isr=0000 handler=0117:00000406 default=0 code=595b8bc0c38d
```

- **Where it happens.** The #DB is at depth 0, outside any IRQ, in ordinary 32-bit game code: `pop ecx; pop ebx; mov eax,eax; ret`.
- **What follows.** Duke's handler takes the error exit (`000Bh`/`0001h` cleanup), and the program returns to the desktop.
- **What the VMM was doing.** It was single-stepping around then: `perf ... db=17/21/18/451` per window, with `cadence_clock ... cli_learned=11 ... cli_control=1` and `irq0_reinjected=351 irq0_lost=1033`.
- **It is intermittent.** Run `2adeb15a` on the same image played and quit cleanly.

This is the TF-leak class:
- the DOOM `popf` case, in `docs/directives/f3-11-doom-irq0-in-service-stall.md` and the TF notes in `docs/design/dos-dpmi-contract.md`;
- the CLI-learning single-step in `dpmi_dispatch.c` (around line 883) and the cadence or IRQ-window logic in `dosvm_sb16.c`.

## Scope

1. **Find every place the host sets TF or a debug condition** to regain control: CLI learning, IRQ-window or cadence stepping, I/O burst yields, and fx-irq0poll's and fx-dosvm-beta1's IRQ0 delivery points.
   - Prove that each host-owned trap is absorbed by the host and never reflected to the client, and that the client's own TF and DR state are preserved.
   - Look in particular at interleavings: a host step pending when an IRQ is reflected, a mode switch, a PM exception, an IRET or POPF of the client that changes TF, a nested IRQ, a fx-irqstack ESPFIX return, and a fault during the step.
2. **Reproduce first.** Write a host test that arms the host single-step at each of those boundaries while a 32-bit client runs ordinary code like the sequence above. It must deliver a #DB to the client on the current code if any path leaks, and none after the fix. A client that sets TF itself must still get its own #DB.
3. **Fix the leak(s)** and keep the CLI-learning and IRQ0-delivery behaviour.
4. **Verification.** Run with `nice -n 19` and leak detection:
   - `bash scripts/test/host_kernel_tests.sh --dosvm`;
   - `tests/host/audio/run.sh`;
   - H57 `--deice`;
   - `test_kernel_latency.py`.

## Rules

- Never commit or stage. No QEMU, `systemd-run` or image builds.
- Never copy game bytes into tracked files.
- Write the report to `build/codex/fx-tfleak-report.md`.
