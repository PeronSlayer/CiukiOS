# fx-digpak: DIGPAK's Sound Blaster auto-detect finds no card

- **Written:** 2026-10-30 14:10 by the lead. Implementer: Codex `gpt-6.1-sol`, effort `xhigh`. **Blocks acc-install-terminal and acc-dos-terminal (Beta acceptance).**
- **Worktree:** `/home/peronslayer/Desktop/CiukiOS-wt-fx-digpak`, branch `wt/fx-digpak` from `wt/integ11b` (`23493b84e`). That base contains fx-audioevid, fx-gameport amendment 4, fx-wackyopl, fx-oplfix and fx-dpmilock; the last one gives `[dpmi] fail` records.

## Evidence

Terminal Velocity shareware 1.2 (`build/downloads/dos-titles/3dtv12.zip`, read-only; never copy its bytes into tracked files) was calibrated on the Beta image `3a7c03d8…`, run `8e2ad1c7`. The serial excerpt is `build/codex/evidence/terminal-8e2ad1c7-serial-2340-2440.log`, with the attach record appended.

- **The route.** TV SETUP, Sound Setup, the Gravis notice, then DIGPAK V3.3 asks "Do you want to auto-detect for the presence of a SoundBlaster? (y/n)".
- **What Y does.** It probes the DSP (`perf_port` 0226h ×22, 022Ch ×8, 022Eh ×5), then falls back to the Sound Capabilities list with Advanced Gravis UltraSound highlighted (the first item), not Sound Blaster 16. The auto-detect found no SB.
- **No transfer starts.** `[vm-audio]` shows only `attach=0 base=220 irq=7 dma=1,5 dsp=4.05` and no play record. DIGPAK never started a DMA transfer, so it gave up at reset, version, or the IRQ/DMA test.
- **The environment.** BLASTER is `A220 I7 D1 H5 T6`.

**Real hardware, DOSBox and Windows 98's SB16 VxD:** DIGPAK's auto-detect succeeds on a Sound Blaster 16 at A220 I7 D1.

## Scope

1. **Find the detection.** Extract the archive into a scratch directory under the worktree's `build/` and identify the program that asks the question (SETUP, a DIGPAK setup program, or `SOUNDRV.COM` candidates). Disassemble only the detection. Record the exact sequence, with addresses: the DSP reset timing (write 1 to 226h, how long it waits, write 0, poll 22Eh bit 7 and read 22Ah for AAh with its timeout loop), the version command E1h, the IRQ test (DSP F2h, or an 8-bit single-cycle DMA transfer with the PIC mask and EOI), the DMA test (8237 programming, count register readback), and every timeout and its wait method.
2. **Reproduce.** Write an independent probe (no game bytes) that performs the same sequence the same way (port timing, PIC handling, DMA register readback, the same CPU mode). It must fail before the fix through the production dosvm SB16 and 8237/8259 emulation (V86 trap path and io_burst fast path).
3. **Fix the class.** Every standard Sound Blaster detection must pass: DIGPAK, the Miles AIL, the Apogee Sound System, HMI SOS, MIDPAK/DIGPAK and Creative's own drivers. Check:
   - the reset handshake and its timing;
   - 22Eh status semantics (bit 7 data available, the 8-bit IRQ acknowledge on read);
   - the F2h IRQ, delivered on IRQ 7 through the virtual PIC with the right IRR/ISR/EOI behaviour;
   - DMA count/address readback during and after a transfer (8237 current count, terminal count in the status register 08h);
   - the 2xEh/2xFh acknowledge ports;
   - DSP E3h copyright and E4h/E8h test registers if used.

   Compare with DOSBox's `sblaster.cpp`, the Creative SB16 hardware programming guide and the 8237/8259 datasheets, and record the sources.
4. **Tests.** The probe from scope 2 must fail before the fix and pass after. Then run sequentially with `nice -n 19` and leak detection:
   - the dosvm section of `scripts/test/host_kernel_tests.sh`;
   - `tests/host/audio/run.sh`;
   - `tests/host/joystick/run.sh`;
   - `test_kernel_latency.py`.

## Rules

- Never commit or stage; never copy game bytes into tracked files. No QEMU, `systemd-run` or image builds.
- Never call a failure a sanitizer limitation unless every functional assertion completed.
- Write the report to `build/codex/fx-digpak-report.md`, with the detection sequence, the cause with file:line, and before and after results. The lead reruns Terminal Velocity on QEMU.

## Lead note (2026-10-30 14:28): withdrawn

The calibration rerun `7936a5de` on the Beta image shows DIGPAK works.
- The list after "auto-detect" is DIGPAK's fixed Sound Capabilities list, with the Gravis UltraSound first.
- Sound Blaster 16 is detected at 220h, IRQ 7, and its test plays (`[vm-audio] play_dma=1 hz=11000 units=35004`).

The session was stopped; nothing from it is merged.
