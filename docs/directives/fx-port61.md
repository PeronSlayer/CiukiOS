# fx-port61: firmware VM port 61h refresh bit toggles once per tick, so BIOS delays stretch ~66×

- **Written:** 2026-11-01 17:20 by the lead. Implementer: a Claude agent (Opus), because Codex is out of usage until 4 November.
- **Worktree:** `/home/peronslayer/Desktop/CiukiOS-wt-fx-port61`, branch `wt/fx-port61` from `wt/beta-img8` (`1e349e267`).

## Evidence

fx-q3vbe found this (`docs/validation/fx-q3vbe.md` on `wt/fx-q3vbe`, candidate 3).

`src/kernel/vm/v86.c` answers a read of port 61h as follows (about line 105):

```c
return (uint8_t)(((v->ticks & 1) ? 0x10 : 0) | ((v->ticks & 2) ? 0x20 : 0));
```

Bit 4 is the refresh request toggle (PIT channel 1). Here it changes once per firmware-VM tick of 1 ms. On a PC/AT-compatible machine it toggles about every 15.085 µs.

Video and system BIOS delay routines count bit 4 transitions to wait a fixed time, for example "wait N × 15 µs". Under our model those delays last about 66 times longer.

What the T23 trial of img8 (`712f000a`) shows:
- the DOS full-screen VBE 4F02h call took 1086 ms;
- mode 13h took about 470 ms;
- Quake III's return to the desktop mode ran out its 2 s budget (fx-q3vbe);
- an earlier image's input BIOS call timed out in an `in al,61h` loop.

Every firmware call that the desktop, DOS full screen and input paths make pays this cost.

## Scope

1. **Research and cite in `docs/validation/fx-port61.md`:**
   - the port 61h bit definitions (IBM PC/AT Technical Reference, Intel 8254 / ICH datasheet NMI_SC register: bit 4 REF_TOGGLE and bit 5 TMR2_OUT_STS);
   - the refresh period;
   - how BIOSes use it. The SeaBIOS `pit` / `timer.c` delay fallback and the IBM AT BIOS `WAITF` are good examples.
   - Also compare the DOS VM model (`dosvm_pit.c`, channel 1 out), which may already be time-based.
2. **Make bit 4 in the firmware VM follow real elapsed time** from the kernel's TSC or monotonic microsecond clock, at the 15.085 µs period.
   - A tight polling loop must see the toggles at the real rate, never faster.
   - Bit 5 must reflect PIT channel 2 output from the same model as the firmware VM's PIT counter reads (`pit_count`).
   - Audit the class:
     - every other place where a VM or the kernel emulates ports 61h, 40h–43h or the PIT;
     - any firmware-VM timing derived from `ticks` that BIOS code can busy-wait on, such as the PIT counter read-back granularity and the 40:6C tick.
3. **Measure in a host test** with a modelled BIOS delay loop (count N bit 4 transitions). Before the fix the loop takes about 66 times its nominal time; after, it takes its nominal time ±10 %. If an existing biosvm/v86 host model can replay a VBE 4F02h mode set, report its duration before and after.
4. **Tests** (`nice -n 19`):
   - `scripts/test/host_kernel_tests.sh`, including `v86_test` and the biosvm tests;
   - the DOS PIT and dosvm tests;
   - `tests/host/test_display_*.py`.

## Rules

- Never commit or stage. No QEMU, `systemd-run` or image builds.
- Do not touch the files fx-q3vbe changed (`savage2d.*`, `fbdev.c`, the `biosvm.c` quarantine code) beyond what this fix needs. Report any overlap.
- Write the report to `build/codex/fx-port61-report.md`.
