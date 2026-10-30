# fx-rottirq: ROTT's sound setup hangs with the Sound Blaster IRQ never delivered

- **Written:** 2026-10-30 14:55 by the lead. Implementer: Codex `gpt-6.1-sol`, effort `xhigh`. **Blocks acc-install-rott and acc-dos-rott (Beta acceptance); probably affects every Apogee Sound System game.**
- **Worktree:** `/home/peronslayer/Desktop/CiukiOS-wt-fx-rottirq`, branch `wt/fx-rottirq` from `wt/integ11b` (`820f70eac`). That base contains fx-gameport amendment 4, fx-audioevid, fx-wackyopl, fx-oplfix and fx-dpmilock (`[dpmi] fail` records).

## Evidence

Rise of the Triad shareware's SNDSETUP was calibrated on the Beta image `3a7c03d8…`, run `cc491415`. `build/codex/evidence/` holds the serial excerpt `rott-cc491415-serial-2300-2480.log` and the screens.

- **The route.** Setup Sound FX, Sound Blaster, "Use Current Settings" (220, IRQ 7, DMA 1/5), 4 voices, mono, 8-bit mixing, then Enter.
- **What happens at that Enter.** `[vm-audio] vm=1 play_dma=1 hz=11000 units=256` (serial line 2338). SNDSETUP starts its test or transition sound and ROTT's screen wipe. The screen then freezes half-drawn for the rest of the run, about 5 minutes. The VM is not hung in the kernel: it stopped in order at EXIT.
- **During the freeze, each 2 s window:**
  - `perf … timer=173 … pm=0 busy_pm=550-620 idle_hlt=0`;
  - `perf_cost cause=rm_int exits=24,000-27,000 us=550-720 ms`;

  That is about 12,000 reflected real-mode interrupts per second, with no HLT.
- **Sound Blaster cadence.**
  - From line 2451 on, every window shows `cadence blocks=215 merged=215 ack_max_ms=0 irq_latency_max_us=0 … descheduled=1348 if_clear=1950`.
  - The first window shows `merged=110 ack_max_ms=8 irq_latency_max_us=8236 if_clear=1062`.
  - After the first few blocks no SB IRQ is delivered or acknowledged, and `if_clear` keeps growing.
- **Ports.** Before the freeze they show 03C5 and 0224/0225 (the mixer); during it, only 0020.

**The likely reading.** The guest loops through INT calls with IF clear, or IRQ 7 stays masked or never re-raised after a missed EOI. Either way, SNDSETUP waits forever for its sample-done interrupt. On real hardware and on Windows 98's SB16 driver it plays and continues.

**Source available.** ROTT's source release (Apogee, 2002, GPL; for example the `rott` / `rottexpr` repositories) includes the Apogee Sound System `audiolib` (`blaster.c`, `multivoc.c`, `dma.c`, `irq.c`). Read the Sound Blaster interrupt service, the DMA setup, the voice-done wait and the timer hooks there. Wacky Wheels uses the same library.

## Scope

1. **Find the loop.**
   - **What the guest is doing.** From audiolib and the evidence, determine which INT the guest reflects 12,000 times per second (likely INT 8 chaining, INT 2Fh/16h polling, or an IRQ handler re-entering) and why IF stays clear.
   - **Our side.** Check our side: the V86 reflection of hardware IRQs while VIF is clear, IRQ 7's IMR/ISR/IRR state in the virtual PIC, the EOI the library sends (specific EOI to the master PIC; the slave is not involved for IRQ 7), SB 8-bit IRQ acknowledge on 22Eh, auto-init versus single-cycle DMA, and the "spurious IRQ 7" rule (an IRQ 7 with ISR bit 7 clear on real 8259s).
   - **The `vm_perf_vector` counters.** If they are needed, reproduce them in the host harness.
2. **Reproduce.** Write an independent probe (no game bytes) that programs the SB16 and the 8237 the way audiolib does: the same DSP commands, auto-init or single-cycle, block size, IRQ handler with the same EOI sequence and IF handling, and the same wait loop. It must hang or time out before the fix and complete after it.
3. **Fix the class.** Every hardware IRQ the virtual SB raises must be delivered once the guest makes it deliverable: IF set, IMR clear, ISR free, EOI received. A missed or merged block must never leave the PIC or the DSP waiting for an acknowledge that cannot come. Compare with DOSBox (`pic.cpp`, `sblaster.cpp`) and the 8259A datasheet, including the specific-EOI and spurious-IRQ7 rules, and record the sources.
4. **Tests.** The probe from scope 2. Then run sequentially with `nice -n 19` and leak detection:
   - the dosvm section;
   - `tests/host/audio/run.sh`;
   - `tests/host/joystick/run.sh`;
   - `test_kernel_latency.py`;
   - H57 `--deice` (or `--fork-artifacts=/home/peronslayer/Desktop/CiukiOS-wt-integ11b/build/host/dos/h57/fork-a`).

## Rules

- Never commit or stage; never copy game bytes into tracked files. No QEMU, `systemd-run` or image builds.
- Never call a failure a sanitizer limitation unless every functional assertion completed.
- Write the report to `build/codex/fx-rottirq-report.md`. The lead reruns ROTT on QEMU.
