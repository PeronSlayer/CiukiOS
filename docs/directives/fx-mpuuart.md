# fx-mpuuart: Descent II hangs at exit polling the MPU-401 status port

- **Written:** 2026-11-03 23:15 by the lead. Implementer: Codex `gpt-6.1-sol`, effort `xhigh`.
- **Worktree:** `/home/peronslayer/Desktop/CiukiOS-wt-fx-mpuuart`, branch `wt/fx-mpuuart` from `wt/fx-gamecal` (`733896b12`).

## Evidence

fx-gamecal (`docs/validation/fx-gamecal.md`, item D1; report `build/codex/fx-gamecal-report.md` in the main tree), runs `556883af` and `569305d5` on beta-img16 `efc55365`. Serial excerpts are quoted in the validation document; copies are in `/tmp/claude-1000/-home-peronslayer-Desktop-CiukiOS/88756c13-25ec-415c-b3bb-f5ae18059100/scratchpad/keep`, read-only.

**What happens at exit**, after the order screen:
1. Descent II masks every IRQ except the keyboard.
2. It spins reading only MPU-401 status port 0331h, which returns `0x3f` (DSR clear: data available).
3. It never reads data port 0330h, and the 120 s return wait expires.

**Lead hypothesis** (from fx-gamecal): `mpu_byte()` in `src/kernel/vm/dosvm_sb16.c` (about line 604) queues an ACK (0FEh) for every reset command, even in UART mode. A real MPU-401 in UART mode ignores every command except reset. DOSBox's `MPU401_WriteCommand` in UART mode resets to intelligent mode, and its handling of the ACK is the reference.

## Scope

1. **Establish the exact MPU-401 behaviour** in UART and intelligent mode from the Roland MPU-401 technical reference and the DOSBox/DOSBox-X sources:
   - command 0FFh (reset) in each mode;
   - 03Fh (enter UART);
   - when an ACK is queued;
   - how DSR and DRR read in each state;
   - what a read of 0330h returns.

   Cite the sources in `docs/validation/fx-mpuuart.md`.
2. **Fix the emulation** so that the state Descent II polls clears as on real hardware. Check the other MPU users (DOOM-engine titles, Duke 3D with General MIDI, the Windows MIDI path through the DOS VM, if any) for the same class.
3. **Add a record** `[dosvm] mpu reset mode=uart|intelligent ack=0|1`, rate-limited, so the next run proves the state.
4. **Tests** (`nice -n 19`, focused, one at a time):
   - a host test reproducing the exit sequence (UART mode, reset, status polling): the loop ends;
   - the SB16/MPU host tests;
   - the dosvm audio group of `scripts/test/host_kernel_tests.sh` only.

## Rules

Those of `launch-codex.sh`. The report goes to `build/codex/fx-mpuuart-report.md`. The lead re-explores Descent II in QEMU.
