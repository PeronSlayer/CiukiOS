# fx-irq0poll: IRQ 0 ticks are lost while a guest polls port 60h

- **Written:** 2026-10-30 18:21 by the lead. Implementer: Codex `gpt-6.1-sol`, effort `xhigh`. **Blocks acc-dos-cosmo; it likely affects every game that polls the keyboard port in a wait loop.**
- **Worktree:** `/home/peronslayer/Desktop/CiukiOS-wt-fx-irq0poll`, branch `wt/fx-irq0poll` from `wt/integ-beta` (`2b57080e3`). That base contains fx-gameport amendments 1–4: the bounded IRQ 0 backlog and the coherent guest timer timeline.

## Evidence

Cosmo's gameplay calibration ran on the Beta image `bfb587cd…`, run `c3e54603`. The perf records are in `build/codex/evidence/cosmo-c3e54603-perf.log`.

- **What happens.** "Now entering level 1" stays on screen for more than 130 s; it took about 67 s on the earlier image. The game clock runs about 5.6 times slower than it should.
- **Normal windows** (about 2 s each): `exits=6027 gp=4816 timer=1160`, about 580 IRQ 0 per second. That matches the 560 Hz PIT Cosmo programs while AdLib music plays.
- **Polling windows:** `exits=42638 gp=42426 timer=201` with `perf_port port=0060 exits=42246 us=968026`. About 0.97 s of every 2 s go to port 60h traps, and IRQ 0 delivery drops by about 5.6 times.
- **Cosmo's code** (cosmodoc, https://cosmodoc.org/topics/pc-speaker-and-timing-functions/):
  - `gameTickCount` counts 140 ticks/s from IRQ 0 with the PIT at 560 Hz;
  - `WaitSoft` polls `inportb(0x60) & 0x80`;
  - `WaitHard` spins on `gameTickCount`.

  Every lost tick stretches every wait.

**Real hardware, DOSBox and Windows 98:** IRQ 0 arrives at the programmed rate however hard the guest polls a port. Windows 98's VTD keeps virtual timer interrupts owed and delivers them as soon as the VM can take them.

## Scope

1. **Find why ticks are lost on the port 60h path.** Candidates:
   - the burst fast path (`dosvm_io_burst.inc`) or the keyboard trap retires many IN instructions without returning to the IRQ injection point;
   - the PIT timeline is not advanced by the trapped-I/O time;
   - the bounded backlog (fx-gameport) drops ticks instead of keeping them owed while the guest is busy with IF set.

   Name the file and line, and say whether 64h, 61h and 3DAh behave the same.
2. **Fix the class.** While IF is set and IRQ 0 is unmasked, a guest polling any trapped port (60h, 64h, 61h, 201h, 3DAh, 388h and the SB ports) receives IRQ 0 at the programmed rate. While the guest cannot take them, owed ticks are delivered up to the existing bound, and the bound is never reached during ordinary polling.
3. **Keep fx-gameport's guarantees:** a bounded backlog after descheduling, a coherent timeline, and HLT wakeups.
4. **Tests.**
   - A probe that programs the PIT to 560 Hz, counts IRQ 0 in an ISR, and polls port 60h (and 3DAh) in a tight loop for a modelled second: it must see 560 ± a small tolerance before and after the fix, and fail before.
   - The existing timer pacing, gameport and scheduler replay tests.
   - Run with `nice -n 19` and leak detection:
     - `bash scripts/test/host_kernel_tests.sh --dosvm`;
     - `tests/host/joystick/run.sh`;
     - `tests/host/audio/run.sh`;
     - `test_kernel_latency.py`.

## Rules

- Never commit or stage. No QEMU, `systemd-run` or image builds.
- Write the report to `build/codex/fx-irq0poll-report.md`. The lead reruns Cosmo on QEMU.
