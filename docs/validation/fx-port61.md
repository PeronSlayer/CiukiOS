# fx-port61: firmware VM port 61h refresh toggle at the real 15 us period

Directive: fx-port61 (`docs/directives/fx-port61.md`, in git history). Origin: fx-q3vbe
candidate 3 (`docs/validation/fx-q3vbe.md` on `wt/fx-q3vbe`). Host evidence
only; no QEMU, no image.

## Sources

- Intel 82801DB ICH4 datasheet, document 290744-001 (May 2002),
  [bitsavers copy](https://bitsavers.mirrorservice.org/components/intel/_dataSheets/290744_82801DB_IO_Controller_Hub_4_ICH4_200205.pdf):
  - 5.6 (p. 341): counter 1 "provides the refresh request signal and is
    typically programmed for Mode 2"; counter 2 is the speaker tone, enabled
    through port 61h; counter clock 1.193 MHz (838 ns).
  - 9.7.1 NMI_SC, I/O 61h (p. 342): bit 5 TMR2_OUT_STS "reflects the
    current state of the 8254 counter 2 output"; bit 4 REF_TOGGLE "toggles
    from either 0 to 1 or 1 to 0 at a rate that is equivalent to when refresh
    cycles would occur"; bits 0–3 are R/W (counter 2 gate, speaker data,
    SERR#/IOCHK# enables). The T23's ICH3-M has the same register.
- IBM PC AT BIOS (Technical Reference listing, version 3), transcribed in
  [Gawlas/IBM-PC-BIOS](https://github.com/Gawlas/IBM-PC-BIOS/tree/master/IBM%20PC%20AT/AT%20BIOS%20V3):
  - `TEST1.ASM`: POST programs counter 1 with `54h` (timer 1, LSB, mode 2)
    and count 18 ("START REFRESH TIMER"), then checks that bit 4 of PORT_B
    toggles both ways.
  - `TEST4.ASM` `WAITF`: "(CX) = COUNT OF 15.085737 MICROSECOND INTERVALS
    TO WAIT, MEMORY REFRESH TIMER 1 OUTPUT USED AS REFERENCE", exit "PLUS OR
    MINUS 16 MICROSECONDS". The loop is `IN AL,PORT_B / AND AL,REFRESH_BIT /
    CMP AL,AH / JE / MOV AH,AL / LOOP`: every change of bit 4 counts once.
  - `DSKETTE.ASM`: "MOV CX,66 ; COUNT AT 15.085737 US PER COUNT / CALL WAITF
    ; DELAY FOR 1 MILLISECOND".
  - 18 / 1 193 182 Hz = 15.0857 us per refresh request (= per bit 4 change).
- [U-Boot `arch/x86/lib/i8254.c`](https://coral.googlesource.com/uboot-imx/+/refs/tags/0.4/arch/x86/lib/i8254.c):
  programs counter 1 to mode 2, count 18, "required for legacy purpose as
  some codes like vgabios utilizes counter 1 to provide delay functionality".
- [PCjs, "Improved support for PC AT machines"](https://www.pcjs.org/blog/2014/10/17/):
  the later AT BIOS needs the refresh bit to change at roughly 16 us
  intervals, because hard-coded delay loops were replaced by refresh counts.
- [SeaBIOS rel-1.16.3 `src/hw/timer.c`](https://raw.githubusercontent.com/coreboot/seabios/rel-1.16.3/src/hw/timer.c):
  `timer_read` uses the TSC, else the PM timer (`PMTIMER_HZ 3579545`,
  `PMTIMER_TO_PIT 3`), else counter 0 latched by the 8254 read-back command
  `PM_SEL_READBACK|PM_READ_VALUE|PM_READ_COUNTER0`; `udelay`/`ndelay` busy-wait
  on `timer_check`. `tsctimer_setup` gates counter 2 (61h bit 0), loads a
  mode-0 count and polls 61h bit 5 (`PPCB_T2OUT`) until it rises.
- [QEMU `hw/audio/pcspk.c`](https://gitlab.com/qemu-project/qemu/-/raw/master/hw/audio/pcspk.c):
  `pcspk_io_read` flips `dummy_refresh_clock` on every read (faster than real
  hardware for any poller) and returns counter 2's gate and OUT from its 8254
  model. CiukiOS does not copy this: a delay must never end early.
- [Intel 8254 datasheet](https://www.scs.stanford.edu/10wi-cs140/pintos/specs/8254.pdf):
  modes 0–5, gate behaviour, read-back command (bit 5 = 0 latches the count).

## Findings (audit of the class)

| Place | Before | Defect |
| --- | --- | --- |
| `v86.c` 61h bit 4 (firmware VM) | `ticks & 1` (1 ms) | one change per ms instead of per 15.085 us: x66.3 |
| `v86.c` 61h bit 5 | `ticks & 2` | not counter 2; a programmed one-shot could end early |
| `v86.c` counters 40h–42h | `0 - ticks*1193`, all channels | 1 ms steps; channel 2 programming ignored; read-back ignored |
| `v86.c` QEMU PM timer 608h | `ticks * 3579` | 1 ms steps: a SeaBIOS `udelay(10)` waits up to 1 ms |
| BDA 40:6C during firmware calls | frozen (kernel owns IRQ0, firmware INT 08h never runs) | a BIOS waiting for a tick spins to the deadline |
| `dosvm_pit.c` 61h bit 4 (DOS VMs) | raw OUT1, counter 1 mode 2 at 65536 | OUT1 is low one clock in 65536: a guest WAITF never ends |
| `dosvm_pit.c` other ports | TSC-based guest clock, full 8254 | none found |
| `core/entropy.c`, `probes/probes.c` | physical PIT/61h | real hardware, not an emulation |
| `src/vm/guest_peripherals.c` | 0.8 line, not in the F0 kernel | out of scope |

The T23 trial figures fit the first row: 4F02h(101h) 1086 ms and mode 13h
~470 ms would be about 16 ms and 7 ms of BIOS refresh-count delay; the
img8 Quake III return to 1024x768 needed more than 2 s, i.e. more than about
30 ms of nominal delay; the input family timed out in `e4 61 24 10`.

## Decisions and implementation

1. **Firmware clock** (`biosvm.c` `firmware_clock_us`, `v86.h` `clock_us`):
   the monitor reads the calibrated TSC (`ktime_cycles`/`g_tsc_per_ms`),
   whole ticks without one. `v86_pit_clocks` turns it into 1 193 182 Hz PIT
   clocks; with no clock it keeps `ticks * 1000 us` (DOS monitors never use
   this path; they handle 40h–43h/61h themselves).
2. **61h bit 4** (`v86.c` `pit_io`): a read changes the bit when at least 18
   PIT clocks (one refresh request) elapsed since the last change boundary,
   and re-anchors to the last boundary. So a poller faster than 15 us sees
   exactly the real rate; a slower one sees one change per read, never more
   changes than elapsed refresh requests (no aliasing, no QEMU-style flip per
   read). Clock steps backwards re-anchor without a change.
3. **Counters and bit 5**: counters 0/1 and an unprogrammed counter 2 are one
   free-running 65536 count of the same clock (us granularity); bit 5 is the
   mode-3 square wave of that count. When the firmware programs counter 2
   (control word, LSB/MSB/both), a virtual 8254 counter 2 runs modes 0–5 with
   the one-CLK load delay, gated by the virtual 61h bit 0 (modes 0/4 pause,
   1/5 trigger, 2/3 restart and hold OUT high). Bit 5 and 42h reads come from
   that model. The read-back command latches counts of the selected
   channels (status latching is still not modelled). Writes to 40h/41h and
   control words for counters 0/1 stay ignored; 61h bits 0–3 read back the
   virtual value. Nothing reaches the physical PIT or speaker.
4. **QEMU PM timer**: 3 PM cycles per PIT clock of the same clock.
5. **40:6C**: while a firmware call runs, every monitor entry (the 1 ms
   timer IRQ included) adds the elapsed 65536-clock periods to the physical
   BDA count, wrapping at 1800B0h with the 40:70 flag as the IBM AT
   `TIMER_INT` does. Between calls the count stays as it is.
6. **DOS VMs** (`dosvm_pit.c`): counter 1 starts in its POST state (mode 2,
   LSB, count 18); 61h bit 4 is a flip-flop that changes once per read when
   counter 1 completed at least one period since the previous read (same
   rule as the firmware VM, on the DOS VM's existing guest clock).

## Host evidence (`tests/host/v86_test.c`, `tests/host/dosvm_devices_test.inc`)

Modelled BIOS `WAITF` (count N changes of bit 4, 2 us per poll):

| Delay | Nominal | Before (HEAD `v86.c`) | After |
| --- | --- | --- | --- |
| WAITF(66), firmware VM | 995.7 us | 65 998 us (x66.3) | 994.0 us (x0.998) |
| WAITF(13258), firmware VM | 200 ms | 13 258 ms (x66.3), beyond the 2 s video budget | 200.01 ms (x1.000) |
| WAITF(1000), polls 0.25–8 us | 15.09 ms | — | x1.000 for every poll period |
| WAITF(66), DOS VM | 995.7 us | never ends (0 changes in 10 ms) | 996 us |

"Before" was measured by compiling the unmodified `v86.c` of `1e349e267`
with the same harness; it equals the new model's whole-tick fallback.
Further checks: a 10 ms window never shows more changes than refresh
requests (0.1–72.9 us polls) nor more than one per read; counter 0 read-back
latch and 10 us granularity; counter 2 mode-0 one-shot of 1193 clocks rises
after 999–1005 us and never while the gate is low; mode-3 square wave gives
20 changes in 10 ms; 40:6C midnight wrap and 18.2 Hz rate; TSC conversion.

No host model replays a real VBE 4F02h ROM; scaling the trial figures by
66.3 gives about 16 ms for 4F02h(101h) and 7 ms for mode 13h, plus the
monitor's per-trap cost.

## Limits

- A firmware loop whose poll (trap round trip) exceeds 15 us sees one change
  per read, so its delay stretches by poll/15.085 us (still never shorter).
  The T23 trap cost should be well below that; the next trial's firmware
  call times show it.
- The TSC rate is the boot calibration, as for `udelay`; a SpeedStep change
  after calibration scales firmware time as it scales every TSC delay.
- 8254 status read-back and counter 0/1 programming are not modelled in the
  firmware VM (unchanged policy: the physical PIT belongs to the kernel).
