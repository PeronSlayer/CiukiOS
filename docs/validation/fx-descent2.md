# fx-descent2: Descent II exit at the MPU-401 (beta item 5)

- **Directive:** `docs/directives/fx-descent2.md` (in git history) (2026-11-23).
- **Defect:** fx-gamecal D1 (`docs/validation/fx-gamecal.md`, runs `556883af` and `569305d5` on beta-img16 `efc55365…`). After the order screen, Descent II blanks the screen and spins on MPU status port 0331h with `imr=fffd`. The runner's 120 s `returned` step expires.
- **Result:** the exact driver code was identified by disassembly. The device rule that ends its exit loop is the fx-mpuuart rule already on `main` (`a0bfa2e83`, after beta-img16 was built): a reset in UART mode returns no ACK. The Roland reference now confirms that rule word for word (below). A host test replays the driver instruction by instruction and fails on the code before fx-mpuuart. The same class (DMX, Apogee Sound System, AWE32) was audited and replayed. No kernel source changed in this round.
- **Round 2** (lead decisions of 2026-11-23 01:35): MPU-401 reads on the lean route (§5); the Sound Blaster shutdown that follows has no wait (§6); the devices are reset after an abnormal end (§7); host results (§8).
- **Round 3** (lead decisions of 2026-11-23 02:30): the abnormal-end reset recorded as a CiukiOS deviation (§9); a client that ends inside its own IRQ handler is an abnormal end (§10); HMI's MPU-401 poll loops retired in one exit (§11); host results (§12).

## 1. Where the exit hangs

### The driver

`DESCENT.CFG` of the pinned install has `MidiDeviceID=0xa001` and `MidiPort=0x330` (General MIDI, fx-games20 calibration). HMI SOS loads device A001h from `HMIMDRV.386`, entry `mpu401.com`, "HMI MIDI Driver For MPU 401, Copyright 1993":

- Entry header at file offset 1284Fh: name[32], memory size 301h, image size 2A5h, device A001h.
- Image at 1287Fh, 2A5h bytes, SHA-256 `52e7c4b40e079ea9e00467af14cb26637d23309963b0978660a3c6c9f628c366`.
- The Descent shareware `HMIMDRV.386` carries the byte-identical image at 1284Bh.

Dispatch is `call [AX*4+0BFh]`. The functions used here are entry 2 at 024Ch (send bytes), entry 4 at 0137h (init) and entry 6 at 01D2h (uninit). The driver's code selector has its base at the image start. So fx-gamecal's PCs `0267:01FF` and `0267:0212` are the instructions after the `IN` at 01FEh and 0211h.

Uninit, the exit path (`ndisasm -b 32` of the image):

```
01DF  in al,21h ; save ; or al,0FDh ; out 21h,al   -> imr=fd: only IRQ 1 (fx-gamecal imr=fffd)
01F0  dx = port+1 (0331h)
01F9  mov ecx,3FFFFh
01FE  in al,dx ; and al,80h ; jz 0209 ; loop 01FE  -> loop 1: wait for DSR=0, at most 262,143 reads
0209  mov al,0FFh ; out dx,al                       -> SYSTEM RESET
020C  mov ecx,0FFFFFh
0211  in al,dx ; and al,80h ; jnz 021C ; loop 0211 -> loop 2: wait for DSR=1, at most 1,048,575 reads
021C  dec dx ; in al,dx                             -> one read of 0330h
021F  out 20h,20h ; restore 21h ; retf
```

Init (0137h) masks the PIC the same way and writes FFh. It waits for DSR=0 (at most FFFFh reads, else error word 8), reads 0330h, waits for DRR=0, and writes 3Fh. It then runs a fixed delay of 65,535 status reads, reads 0330h and restores the PIC. Send (024Ch) does nothing when the error word is set. Otherwise it polls DRR (at most FFFFh) before each byte written to 0330h.

The init sequence matches the Nov 3 serial record (`build/lead-scratch/gamecal-descent2/checkpoint.log` line 979, run `569305d5`):

```
[vm-audio] vm=1 gen=8146 mpu rd330=1 wr330=0 rd331=253 wr331=2 uart=1 cmd=ff.3f. data=-
```

The record is printed after 256 accesses: FFh, one DSR read, one data read, one DRR read, 3Fh, then 251 delay reads. The MPU is in UART mode when the game exits.

### What the device answered

| Step | Real MPU-401 (Roland §4.1/§5.3) | CiukiOS before fx-mpuuart (beta-img16) | CiukiOS since `a0bfa2e83` |
| --- | --- | --- | --- |
| Loop 1, nothing at MIDI IN | DSR=1 (`BFh`): all 262,143 reads | `BFh`: all 262,143 reads (PC 01FF, `ax=00bf`) | `BFh`: all 262,143 reads |
| FFh in UART mode | leaves UART mode, **no ACK** | leaves UART mode and queues FEh | leaves UART mode, no ACK (`mpu reset mode=uart ack=0`) |
| Loop 2 | DSR=1 at the first read | `3Fh` (DSR=0, ACK unread) for all 1,048,575 reads (PC 0212, `ax=003f`) | `BFh`: ends at the first read |
| Data read at 021C | empty | FEh (the stale ACK) | FFh placeholder |

Before the fix, the exit polled 1,310,719 times. In run `569305d5` the exit window recorded `perf_port port=0331 exits=34832` in a 2 s window (`DOSVM_SERIAL_INTERVAL` 2000 ms), about 17,400 trapped reads per second. On the T23 a port exit on the ordinary route costs 20-23 µs (fx-fsload, `tests/host/dosvm_exit_bench.c`).

| Exit | Status reads | QEMU TCG at 17,400/s | T23 ordinary route, 20-23 µs |
| --- | --- | --- | --- |
| HMI, before fx-mpuuart | 1,310,719 | about 75 s | 26-30 s |
| HMI, now | 262,144 | about 15 s | 5.2-6.0 s |
| HMI init (every start) | 65,537 | about 3.8 s | 1.3-1.5 s |

A real MPU-401 runs the same loop 1. At about 1 µs per ISA read that takes about 0.26 s.

### Primary sources

- **Roland MPU-401 Technical Reference Manual.** Archive.org item `mpu401technicalreferencemanual`, file `MPU-401 Technical Reference Manual_text.pdf`, SHA-256 `717727321ef1aeec545976b29cdd95f82eb620999b6f98b5e9d4a5b9bdbc1a0a`, read through its OCR text layer (<https://archive.org/details/mpu401technicalreferencemanual>).
  - §4.1 ($FE ACK), p. 14: "An ACK will not be sent back upon sending a SYSTEM RESET to leave the UART MODE ($3F)."
  - §5.3, p. 22: "To return from this mode back to normal MPU-401 operation use the SYSTEM RESET command ($FF). The MPU-401 will not return an ACK ($FE) in this one case."
  - The same manual defines DSR as bit 7 and DRR as bit 6 of the status byte, both active low.
  - fx-mpuuart could not read the scanned Roland pages and relied on the SMSC datasheet and DOSBox. This confirms its rule from the original.
- **DOSBox Staging `src/hardware/audio/mpu401.cpp`** (<https://github.com/dosbox-staging/dosbox-staging/blob/main/src/hardware/audio/mpu401.cpp>):
  - `MPU401_WriteCommand`: `if (mpu.mode == M_UART && val != MSG_MPU_RESET) return;`.
  - Its reset case: `if (mpu.mode == M_UART) { MPU401_Reset(); return; // do not send ack in UART mode`.
  - `MPU401_ReadStatus`: `ret = 0x3f`, then `|= 0x80` when the queue is empty.
  - DOSBox-X `src/hardware/mpu401.cpp` has the same rules (`return; //do not send ack in UART mode`).
- **Linux `sound/drivers/mpu401/mpu401_uart.c`** (<https://github.com/torvalds/linux/blob/master/sound/drivers/mpu401/mpu401_uart.c>):
  - `snd_mpu401_uart_input_close` and `snd_mpu401_uart_output_close` send `snd_mpu401_uart_cmd(mpu, MPU401_RESET, 0)`, which waits for no ACK.
  - `snd_mpu401_do_reset` sends the opening RESET with ack=1.
  - `include/sound/mpu401.h`: `MPU401_RX_EMPTY 0x80`, `MPU401_TX_FULL 0x40`, `MPU401_ACK 0xfe`.
- **Rejected secondary source.** <https://pic.hallikainen.org/techref/io/serial/midi/mpu.html> states the opposite: an ACK follows a reset in UART mode, and 3Fh is never acknowledged. Both claims contradict the Roland manual (§4.1/§5.3 above, and its own ACK rule for commands). Both also contradict the drivers below: Apogee and DMX wait for an FEh after 3Fh.

## 2. The same class in games20

Every games20 title that can drive the MPU-401 was located in its pinned binary (`build/downloads/dos-titles/*-installed`, read-only) or in published source.

| Titles | Library and code | Exit sequence | Exit reads before / now | Music in the catalog install |
| --- | --- | --- | --- | --- |
| descent2, descent | HMI SOS `mpu401.com` (above) | loop 1 (DSR=0, at most 3FFFFh reads), FFh, loop 2 (DSR=1, at most FFFFFh), one data read | 1,310,719 / 262,144 | descent2: GM 330h. descent: OPL 388h (`MidiDeviceID=0xa009`); the same driver if GM is chosen |
| doom, heretic, hexen, raptor | DMX command routine: DOOM.EXE 51F04h, HERETIC.EXE 74924h, HEXEN.EXE 8FDE4h, RAP.EXE 5E174h | called only with 3Fh at start (523F3h…) and FFh at shutdown (524D3h…): DRR poll (at most 7D00h), OUT, DSR poll (at most 7D00h), FEh ends | 2 / 32,001 (a bounded timeout, as on Roland hardware) | SB/OPL (`snd_musicdevice 3`, Raptor `CardType=5`) |
| duke3d, shadowwarrior, rott | Apogee Sound System `MPU401.C` (<https://github.com/videogamepreservation/dukenukem3d/blob/master/audiolib/SOURCE/MPU401.C>; DUKE3D.EXE ED1A8h `MPU_SendCommand`, ED1D8h `MPU_Reset`) | `MUSIC_Shutdown` → `MPU_Reset()` for GenMidi, SoundCanvas, SoundScape and WaveBlaster, result ignored: DRR poll (at most FFFFh), FFh, DSR poll (at most FFFFh) | 2 / 65,536 | SB/OPL (`MusicDevice = 0`) |
| duke3d, shadowwarrior, rott (AWE32 music) | `AWE32.C` `ShutdownMPU` | two DRR-polled FFh resets, each followed by one data read, no ACK wait | finite either way; ends in command mode | not selected |

The other games20 titles do not target the MPU-401 (`coverage_targets.music`): quake uses CD audio, terminal and jazz use digital audio, and the rest use OPL only. Their binaries were not audited further.

**Consequences:**

- Only HMI waits for DSR=1 without a data read, so only HMI could hang on a fabricated ACK. DMX and Apogee now run their documented timeouts at exit (32,000 and 65,535 status reads). That costs about 1.8 s and 3.8 s under TCG, and about 0.7 s and 1.5 s on the T23. Both are finite, and both match real hardware.
- **Starting in an inherited UART mode** behaves as on Roland hardware:
  - DMX's detect sends FFh twice, and the second one ACKs.
  - Apogee's `MPU_Init` retries the reset four times; the second attempt ACKs.
  - AWE32's shutdown also resets twice.
  - HMI resets once and would set its error word 8, which disables its music.
  - The VM never hands that state to a new program. `dosvm_audio_reset` returns the devices to command mode at the shell-input boundary (fx-duke3daudio), and each replayed exit leaves command mode.

## 3. Host tests

`tests/host/dosvm_audio_test.inc`, run from `test_audio` and from `CIUKI_VM_MPU` (`CIUKI_VM_MPU=descent2` runs only these two):

- `test_mpu_hmi_sos_replay` checks the following:
  - It replays HMI init, send and uninit, one guest IN/OUT per instruction, with the driver's bounds and its PIC accesses.
  - Init reads 65,537 status bytes and 2 data bytes, with error word 0.
  - Notes reach MIDI out with one DRR read per byte.
  - Exit loop 1 reads 262,143 times and loop 2 once, the last data read is FFh, and the IMR is restored.
  - The next start initializes again.
  - An inherited UART mode gives error 8.
  - On the code before fx-mpuuart (`a0bfa2e83^` reset rule) it fails at the loop-2 check, printing `exit loop2=1048575 last=fe`.
- `test_mpu_exit_class` checks the following:
  - DMX detect, 3Fh and shutdown FFh: 32,001 reads, a timeout, then command mode.
  - The next DMX detect, and its recovery from inherited UART mode.
  - Apogee `MPU_Init` (one reset), notes and `MUSIC_Shutdown`'s `MPU_Reset`: 65,536 reads, no data read.
  - The next `MPU_Init`, and its two-reset recovery from inherited UART mode.
  - AWE32 `ShutdownMPU` from UART mode: FFh, then FEh, ending in command mode with no ACK pending.

## 4. Gameplay plan for the calibration run

`tests/dos-titles/gameplay/descent2.json` is unchanged and validates:

- `dos_calibrate.py validate`: 20 step files.
- `steps_identity`: `dca7ad0e2ab84db06550757c265a27f7859044b8937c7bdcd41599525902ecc8`.

Its quit phase is fx-gamecal's mapped route: `esc`, 4 s, `ret` (Abort game? YES), 10 s, `up` (QUIT), 3 s, `ret`, 10 s, `ret` (order screen). The recipe follows it with `returned` (120 s, `program returned … early=0`) and `cleanup` (120 s).

**Expected exit evidence on an image built since `a0bfa2e83`:**

1. `[dosvm] mpu reset mode=uart ack=0 vm=<vm> gen=<gen>`.
2. Then `[console] dosbox: program returned vm=<vm> generation=<gen> early=0`, about 15-40 s after the last key under TCG.

A `mode=intelligent ack=1` record would mean the driver was not in UART mode at exit, which this analysis does not explain.

**Open point.** fx-gamecal quotes `irq_wait` records only up to n=43, age 49.5 s, still in loop 2. At 17,400 reads per second the two loops of the old code end after about 75 s. Two explanations remain open:

- the exit window was slower than the sampled one; or
- a second stall follows the MPU uninit (the SB digital driver's shutdown runs next: IRQ 7 was pending and masked).

The pruned runs cannot decide this. The calibration run will.

## 5. Round 2: MPU-401 reads on the lean route (lead decision 1)

The directive's round-2 section ("Lead decisions on round 1", 2026-11-23 01:35) approved four items. This section and
the three that follow record them. Host evidence only: no QEMU, image or hardware run.

### The rule

`lean_mpu_read` (`src/kernel/vm/dosvm.c`) admits byte reads of 330h (data) and 331h (status) to `lean_io`, beside
fx-wc2-pmflags's `lean_dsp_read`. It copies that rule exactly:

- **Route.** The lean route only. The trap-entry route (`dosvm_trap_fast`) is not offered, as for the DSP reads.
- **Handler.** The ordinary exit's handler: `v86_io` → `dosvm_io` → registry → `dosvm_audio_port` → `mpu_byte`.
- **Tail.** `lean_after` decides: any obligation (a pending virtual IRQ, DMA pins, a reschedule, a DPMI return point,
  an EXEC frame) continues through the ordinary tail without emulating again.
- **Excluded.** Writes keep the ordinary route: the reset, Enter UART and MIDI data bytes produce audio events and
  device-state changes. Word and dword reads keep it too.

Bounded side effects, identical on both routes:

- A status read only increments `mpu_diag.rd[1]`.
- A data read increments `mpu_diag.rd[0]` and consumes the pending ACK.
- Neither raises an IRQ: the CiukiOS MPU-401 model raises none (`mpu_byte`; it has no MIDI IN). Neither touches DMA.
- The worker records (`[vm-audio] … mpu rd330=…`, `[dosvm] mpu reset …`) are produced by `dosvm_audio_log` on the next
  ordinary exit. The host timer interrupt always takes the ordinary path, so that is at most one host tick later.
  - **Consequence for the calibration run:** the one-time `[vm-audio] vm=V gen=G mpu rd330=… rd331=…` record is printed at
    the first ordinary exit after the 256th access.
  - Its `rd331` will therefore be larger than the 253 of run `569305d5`: whatever count HMI's start-up delay loop has
    reached by then.
  - `wr331=2 uart=1 cmd=ff.3f.` are unchanged.

### Host bench (`tests/host/dosvm_exit_bench.c`, -O2, no sanitizers)

`exit_cost` cases `rm_mpu_status_331` and `pm_mpu_status_331`: one `IN AL,DX` at 331h, 20,000 exits each. The "before"
column is the same bench built against the sources without `lean_mpu_read` (a scratch copy, §8).

| Case | Route | Host instructions per exit | VM pages touched | Host ns per exit |
| --- | --- | ---: | ---: | ---: |
| V86 `IN AL,DX` 331h | ordinary (before) | 3,802 | 14 | 225 |
| V86 `IN AL,DX` 331h | lean (now) | 2,221 | 11 | 109 |
| PM `IN AL,DX` 331h | ordinary (before) | 5,116 | 17 | 314 |
| PM `IN AL,DX` 331h | lean (now) | 2,434 | 13 | 121 |

`poll_bench` now requires the lean route for 330h and 331h, as it does for 22Ah/22Ch/22Eh:
`port=330 … lean=20000 avg_ns=80`, `port=331 … lean=20000 avg_ns=80`. The bench built without the rule fails that check
(`FAIL 87: v->perf.lean_exits - lean == n`).

### Expected T23 exit time

HMI's `mpu401.com` runs in protected mode (a DOS/4GW client), so the PM row applies. The T23 price comes from two
measured anchors:

- fx-claude-exitcost: 2.5-3 ns per host instruction for a cache-missing exit, plus its pages.
- The measured lean port exit, 8.1 us (fx-exitcost, Duke Nukem 3D's 220h status reads). The ordinary port exit costs
  20-23 us (fx-fsload).

So a lean PM MPU read costs about 6.1 us (2,434 × 2.5 ns) to 8.1 us.

| Path | Status reads | T23 before (ordinary, 20-23 us) | T23 expected now (lean, 6.1-8.1 us) | Real ISA MPU-401 (≈1 us a read) |
| --- | ---: | --- | --- | --- |
| HMI exit, loops 1+2 and the data read | 262,145 | 5.2-6.0 s | 1.6-2.1 s | ≈0.26 s |
| HMI start-up (init) | 65,539 | 1.3-1.5 s | 0.40-0.53 s | ≈0.07 s |
| DMX shutdown reset timeout | 32,001 | 0.64-0.74 s | 0.20-0.26 s | ≈0.03 s |
| Apogee `MPU_Reset` at `MUSIC_Shutdown` | 65,536 | 1.3-1.5 s | 0.40-0.53 s | ≈0.07 s |

**QEMU TCG.** Run `569305d5` measured about 17,400 ordinary MPU reads per second. The host-ns ratio above is 2.1x in V86
and 2.6x in PM, so the HMI exit should drop from about 15 s to roughly 6-8 s. This is an estimate: the TCG cost of the
trap transport itself does not change, and the calibration run measures the real figure.

**Records to read in that run:** `perf_port port=0331` (exits and cost in the exit window) and `vm_perf_lean` (its lean
count).

### Host tests

`test_descent2_mpu_lean` (`tests/host/dosvm_descent2_test.inc`) runs in V86 and in a 32-bit DPMI client, through the
production trap path (`dosvm_trap`):

- It runs a driver's read sequence twice: once with an IPX binding attached, which forces the ordinary route as the
  exit bench does, and once lean. The sequence is a command-mode reset (ACK pending: 3Fh, FEh, BFh, FFh), then Enter
  UART (the same four reads).
- Both routes give the same answers, the same `rd[]` counts (4 and 4), and the same UART and ACK state. The lean run
  retires 8 of 8 exits lean; the ordinary run retires 0.
- A word read of 330h and an `OUT DX,AL` to 331h stay ordinary.
- It replays HMI's whole exit loop through the trap path: 262,143 status reads (all lean), the reset `OUT`, loop 2's
  single read, and the data read (FFh).

Built against the sources without the rule, it fails with `fx-descent2: MPU reads lean=0 of 8 (pm=0)` and
`FAIL 67: lean.lean == 8 && ordinary.lean == 0`.

## 6. Round 2: the Sound Blaster shutdown after the MPU-401 exit (lead decision 2)

### The driver

`DESCENT.CFG` of both pinned installs (Descent II demo and Descent shareware) selects `DigiDeviceID=0xe016`,
`DigiPort=0x220`, `DigiIrq=7`, `DigiDma=1`. HMI SOS loads device E016h from `HMIDRV.386`: entry 2, `sw168s.com`, "HMI
DMA Driver For SB16 8 Stereo".

- **Location.** Header at file offset 31F5h. Image at 3225h, 6E2h bytes.
- **Hash.** SHA-256 `ea346e54bb73b3c5505e698d2e510ecdac18b88a79ff5ce9d177fb8d5fc9660f`, byte-identical in both
  installs.
- **Format.** The file starts with an entry count. Each entry has a 30h-byte header: name[32], memory size, image size,
  device ID, flags.
- **Dispatch.** Entry 0000h jumps to 01E9h, which loads DS from FS and dispatches `call [AX*4+0102h]`.

| AX | Function | Offset | Port accesses (`ndisasm -b 32`) |
| --- | --- | --- | --- |
| 0 | init | 0229h | 226h←1, a delay of FFFFh×10h LOOPs, 226h←0. Polls 22Eh until bit 7 is set (≤FFFFh reads) and 22Ah until AAh (≤FFFFh). Hooks the IRQ vector (0530h: IMR bit set, `out 20h,20h`, DPMI 0100h/0200h/0201h). Mixer 83h←0Bh. |
| 2 | rate | 039Bh | 0514h, 41h, 0514h, rate high, 0514h, rate low |
| 4 | start | 0405h | DMA mode 50h\|ch\|fmt, page, address, count; IMR bit clear (062Eh); DMA unmask; one 22Eh read; 0514h before each of C4h, 20h, length low, length high |
| 5 | stop | 0372h | IMR bit set (0650h), **22Ch←DAh**, DMA mask (0Ah←ch\|4) |
| 1 | uninit | 0354h, 05D9h | **22Ch←DAh**, IMR bit set, DPMI 0201h, INT 21h/25h, DPMI 0101h |
| 6, 7 | pause, continue | 04EDh, 04FDh | 0514h, then D0h or D4h written to **220h** (base+0, the OPL address port), not to 22Ch |

The IRQ handler (0674h in PM, the 06C0h real-mode copy) reads 22Eh and sends a specific EOI (60h|IRQ).

**Bounded and unbounded loops.**

- 0514h is the only unbounded loop in the driver: `in al,dx; and al,80h; jnz` on 22Ch.
- The stop and uninit functions **contain no loop and read no Sound Blaster port**: their only read is the PIC's IMR
  (21h), once, to set the IRQ's mask bit. Each writes the exit-auto-init command DAh without a ready poll, in either
  order with the MIDI driver's exit.
- Init's two reset polls are bounded by FFFFh.
- Functions 6 and 7 never reach the DSP: a driver quirk, unused at exit.

**The other two Sound Blaster drivers.** SETUP can also select the SB Pro and SB drivers in the same file:

- `sbstdrvw.com`, E001h: stop 035Bh, uninit 0333h.
- `sbdrvw.com`, E000h: stop 0336h, uninit 0321h.

In both, stop masks the IRQ and the DMA channel. Uninit restores the vectors and resets the DSP (0542h, 0575h), with the
same two FFFFh-bounded polls; the SB Pro driver first writes mixer 0Eh←0. Their only unbounded polls are the inline
write-ready loops of rate and start.

**The library.** `D2DEMO.EXE` is a DOS/4GW-bound LE: stub at 352A4h, LE header at 37B5Ch. It contains Parallax's
`$Id: digi.c 2.22 1995/12/14` and the HMI SOS library.

- The MIDI shutdown path at object-1 offsets 9EF3Fh-9EFC5h sends CC 79h (reset all controllers) and CC 7Bh (all notes
  off) on 16 channels through the driver's send. Each byte follows one DRR poll, bounded by FFFFh. It then calls the
  driver's uninit (round 1's loops).
- The library's DMA position read (980D5h: flip-flop clear and two counter reads) and its PIT channel 2 timer
  (98010h-980ADh) have no device wait at exit. The delay helper at 9807Ch busy-waits on PIT channel 2, which counts
  while the 61h gate is on (8254 model, `dosvm_pit.c`).
- The digital uninit's call path goes through per-driver function tables. I did not trace it instruction by
  instruction. Because stop and uninit have no loop and poll no device, the order of the calls cannot create a wait.

### What CiukiOS answers

- **22Ch (write status).** `dosvm_sb16.c` returns 7Fh (bit 7 clear, ready) except while the guest holds reset high.
  HMI never polls 0514h in that window, so every 0514h call ends at its first read.
- **Creative's guide.** The *Sound Blaster Series Hardware Programming Guide*, ch. 2 ("Writing to DSP"), polls 2xCh
  bit 7 the same way: "If bit-7 is 0, the DSP buffer is empty and is ready to receive commands or data".
- **DOSBox Staging.** `src/hardware/audio/soundblaster.cpp` `write_buffer_at_capacity()` reports a full buffer while
  the DSP is in reset or reset-wait. While DMA runs, it reports space on every eighth read, so the same loop ends within
  eight reads there.
- **DAh.** It sets `exit_pending` on the running 8-bit auto-init transfer. Creative's guide (p. 6-29) says DAh "Exits at
  the end of the current 8-bit auto-init DMA block transfer, and terminates the I/O process". DOSBox's `case 0xda` clears
  `autoinit` ("Should stop itself").
- **After the DMA mask.** The DSP's DREQ goes unanswered, so it waits ("DREQ unanswered … the DSP waits",
  `dosvm_sb16.c`) and raises no block IRQ. IRQ 7 is masked anyway. Nothing in the guest waits for that transfer.
  The shell-boundary reset, or the next program's DSP reset, ends it.
- **DSP reset.** It answers AAh at once: 22Eh bit 7 is set and 22Ah holds AAh on the first reads. Creative's guide
  (p. 2-3) gives "about 100 microseconds" on hardware.

### Host test

`test_descent2_hmi_sb_exit` replays, instruction by instruction:

1. `sw168s.com`'s init, rate and start (8-bit stereo auto-init, DMA 1, IRQ 7), with the IRQ handler's acknowledge.
2. Round 1's HMI MPU-401 init.
3. Descent's exit: the MIDI driver's uninit (262,143 + 1 status reads), then the SB stop and uninit.

It runs in two variants: with IRQ 7 pending and masked across the MIDI exit, as fx-gamecal recorded, and without.

It checks that:

- stop and uninit read no Sound Blaster or MPU-401 port (only the IMR, to mask IRQ 7);
- all 7 of the 0514h polls end at their first read, including one made after the exit with the channel masked;
- no IRQ becomes deliverable in the next 80 ms;
- the next start's DSP reset answers AAh at the first poll;
- the next HMI MPU init gets its ACK;
- `sbstdrvw.com`'s and `sbdrvw.com`'s uninit DSP resets stop a running auto-init transfer with 1+1 reads.

This test pins the behaviour. It also passes in the scratch variant without the abnormal-end reset (§8), whose Sound
Blaster and MPU-401 device code is round 1's: **no stall exists in the SB shutdown**.

**The round-1 open point.** fx-gamecal's `irq_wait` record at n=43 (49.5 s, still in loop 2) is therefore not explained
by a second device stall after the MPU exit. Exit windows slower than the sampled 17,400 reads per second remain the
explanation; the calibration run will show it.

## 7. Round 2: reset after an abnormal end (lead decision 3)

### Rule

When a program in the EXEC chain ends with DOS termination type 1 (Ctrl-C or Ctrl-Break) or 2 (critical-error Abort),
the monitor resets the audio devices at the **outer** EXEC return: the MPU-401 (UART mode, ACK), the DSP and transfer,
the 8237 channels and the OPL. It does not wait for the shell's input boundary. The reset is the same
`dosvm_audio_reset` that fx-duke3daudio runs at that boundary.

**Why.** A program that ends abnormally runs no shutdown code. A batch file's next line then inherits UART mode and a
running transfer. HMI's single reset gets no ACK from UART mode (Roland §4.1/§5.3, round 1), so the next Descent runs
without music (error 8). The test shows exactly that for a normal end with errorlevel 1, where the deferred rule
correctly keeps the state.

### Where the termination type comes from

The type is read at the EXEC frame's completing IRET, from the word INT 21h/4Dh would return. That is K2043
`_return_code` at SDA+14h, which fx-bc-dospipe already reads (`dosvm_file_return_code`): AL is the exit code, AH the
termination type.

- **RBIL INT 21h/AH=4Dh**
  (<https://mirror.cs.msu.ru/oldlinux.org/Linux.old/docs/interrupts/int-html/rb-2976.htm>): AH is 00h normal (INT 20h,
  INT 21h/AH=00h, AH=4Ch), 01h Control-C abort, 02h critical error abort, 03h terminate and stay resident.
- **FreeDOS kernel**, the lineage of the unified kernel's 2043 fork, `third_party/freedos/kernel-master`:
  - `inthndlr.c` `case 0x4c` (lines 1106-1112): `if (break_flg) … term_type = 1;`, then
    `return_code = lr.AL | (term_type << 8)`.
  - `procsupt.asm` 261: the INT 23h path sets `_term_type` to 1.
  - `entry.asm` 768: the INT 24h Abort sets `_term_type` to 2.

### Mechanism

- **Latch.** The type is latched at any depth (`v->audio.abnormal_term`). An abnormal end inside a launcher does not
  reset the devices while that launcher still runs. The outer return, where only the shell or batch processor runs,
  consumes the latch.
- **Guards.** The reset is skipped (the deferred rule applies) when:
  - the EXEC failed (CF set);
  - the EXEC stack overflowed (`exec_overflow`);
  - the kernel is unbound (no SDA word);
  - a DPMI client is still active or resident. These are fx-duke3daudio's shell-boundary guards.
- **Record.** `dosvm_audio_abnormal_reset` (`dosvm_sb16.c`) runs the reset and leaves a coalesced record for the worker,
  printed outside the trap: `[dosvm] audio reset cause=abnormal term=<1|2> mpu_uart=<0|1> sb_active=<0|1> vm=<id> gen=<g>`.
  The retire lifecycle record is the existing one.
- **External synth.** The reset also bumps the F4 source epoch (`audio_vm_quiesce`), so the refill worker releases the
  physical MIDI owner (`slot_reset` → `midi_release`), as at the shell boundary.

### What is not covered, and why

- **CPU faults.** A CPU fault in a DOS program does not end the program in CiukiOS: it stops the whole VM (`DOSVM_FAULT`).
  `default_exception` in `dpmi_dispatch.c`: "Fatal here terminates this VM only"; V86 vectors below 20h give `-EFAULT`.
  Windows 3.1 and 9x do the same: the VMM sends `VM_Not_Executeable` with `VNE_Crashed` and tears the VM down (Virtual
  Device Adaptation Guide, <https://fragglet.github.io/dos-help-files/vdag31qh.hlp/VM_Not_Executeable.html>). The VM's
  devices go with it. `dosvm_destroy` calls `audio_vm_detach` before `dosvm_audio_close`, and the refill worker then
  releases the physical MIDI owner.
- **Extender crash reports.** An extender that reports a client fault itself and leaves through INT 21h/4Ch, such as
  DOS/4GW's register dump, ends with termination type 0. DOS cannot tell that apart from an errorlevel (a decision is
  listed in the report). The fx-dosvm-beta1 `[dpmi] exit_in_irq` record already names a client that ended inside its
  own IRQ handler.
- **Windows 98.** Windows 98 does not reset sound hardware when a program in an MS-DOS Prompt ends with Ctrl-C. VxDs
  receive VM lifecycle messages, not program ends. This reset is the lead's CiukiOS decision, applied where fx-duke3daudio
  already retires the devices.

### Host test

`test_descent2_abnormal_end` uses the production EXEC observer (`duke_exec_return`) on a bound kernel whose SDA sits at
3300:0000.

- **Normal end, errorlevel 1.** The devices are kept; the next HMI init fails with error 8 (the class).
- **Ctrl-C** (word 0100h) at the outer return:
  - the MPU-401 leaves UART mode with no ACK;
  - the DSP transfer stops and all 8 DMA channels are masked;
  - `reset_pending` is cleared;
  - the record prints `term=1 mpu_uart=1 sb_active=1`;
  - the next HMI init succeeds.
- **Critical-error Abort** (0253h) at depth 2: the devices are kept while the launcher runs, and the launcher's normal
  outer return resets them (`term=2`).
- **No reset:** TSR (0300h), a failed EXEC with a stale 0100h word, an unbound kernel, a remaining DPMI client, and an
  overflowed EXEC stack. In each case the latch is consumed.
- **Shell boundary.** It still retires a deferred chain.

Built against the sources without the reset, the test fails with `fx-descent2: Ctrl-C end left the MPU-401 in UART mode`
and `FAIL 293`.

## 8. Round 2: host results (lead decision 4)

All runs used the final sources and ran one at a time under `nice -n 19` (the report has the exact commands).

| Run | Result |
| --- | --- |
| `host_kernel_tests.sh --dosvm` | `SUMMARY dosvm: groups=24 failed=0` (includes dosvm-default, dosvm-audio-cost, dosvm-exit) |
| `dosvm_test` (default) | `dosvm host tests: PASS (189284972 checks, max record 237 bytes)`, 75 s |
| `CIUKI_VM_MPU=descent2` | 5 fx-descent2 rows PASS (round 1's two, round 2's three) |
| `CIUKI_VM_MPU=1`, `CIUKI_VM_AUDIO=1`, `CIUKI_VM_DUKE3DAUDIO=1`, `CIUKI_VM_ACC18_AUDIO=1`, `CIUKI_VM_EXCEPTIONS=1` | PASS |
| `dosvm_exit_bench` | PASS: `poll_bench` 330h/331h lean 20000/20000; `rm_mpu_status_331` 2,221 and `pm_mpu_status_331` 2,434 host instructions |
| `dos_calibrate.py validate` | `PASS: 20 step files, 580 verified steps; 15 install20 titles calibrated` |
| `tests/host/test_dos_calibrate.py` | `Ran 69 tests`, `OK` |
| i686 kernel compile, `build_kernel.py` CFLAGS (4 KiB frame limit) | all 61 `src/kernel/vm/*.c` units and the 3 probe units that include `dosvm_internal.h`: exit 0 |

Negative controls were built from a scratch copy of the sources, so the worktree was never edited:

| Variant | Result |
| --- | --- |
| Without `lean_mpu_read` | `dosvm_test` fails `FAIL 67` (`MPU reads lean=0 of 8`); `dosvm_exit_bench` fails `FAIL 87` in `poll_bench` |
| Without the abnormal-end reset | `dosvm_test` fails `FAIL 293` (`Ctrl-C end left the MPU-401 in UART mode`). The SB exit replay passes in this variant: its device code is round 1's. |

No public ABI or SDK header changed, and no app or SDK C file changed.

## 9. Round 3: the abnormal-end reset is a CiukiOS deviation (lead decision on round 2's decision 2)

The directive's round-3 section ("Lead decisions on round 2", 2026-11-23 02:30) accepted round 2's reset after an
abnormal end (§7) as a CiukiOS decision with no Windows 98 precedent. This section records it as a deviation.

- **What Windows 98 does.** Device state is kept per virtual machine. The Windows 98 Resource Kit, chapter 28, "The
  Virtualization Driver" (`build/rskt/wrkc28_3.htm`): a VxD "keeps track of the status of the device for any
  application that uses the specific device" and "ensures that the device is in the correct mode of operation whenever
  an application continues". The unit the VxDs see is the VM: they receive VM lifecycle messages (§7), not the end of a
  program inside an MS-DOS Prompt. A program that ends with Ctrl-C inside an MS-DOS Prompt therefore leaves an MPU-401
  in UART mode for the next program in the same VM. Chapter 25 (`wrkc25_3.htm`) describes the VM window closing after
  its batch file ("Close on exit"); the VM's own end is the only device boundary there.
- **What CiukiOS does.** When a program in the EXEC chain ends abnormally, the audio devices of the VM (MPU-401, DSP and
  transfer, 8237 channels, OPL) are reset at the outer EXEC return (§7). Since round 3 an abnormal end is a DOS
  termination type 1 or 2, or a DPMI client that ended inside its own hardware interrupt handler (§10).
- **Why.** A program that ends abnormally runs no shutdown code. CiukiOS runs batch files and the desktop's launches in
  one long-lived VM, and the next line of a batch file starts before the shell's input boundary, where fx-duke3daudio
  already resets the devices. HMI SOS resets the MPU-401 once at start-up; from an inherited UART mode that reset gets
  no ACK (Roland §4.1/§5.3, §1) and the game runs without music (error 8, §7's test). A real machine has the same
  failure, and so does Windows 98; the deviation removes it.
- **Bounds of the deviation.** The reset is the one the shell boundary already runs (`dosvm_audio_reset`), at a point
  where only the shell or batch processor runs (the outer EXEC return). The guards of §7 still apply (a failed EXEC, an
  EXEC stack overflow, an unbound kernel, a remaining DPMI client). Normal ends keep the deferred rule. The comment of
  `dosvm_audio_abnormal_reset` (`src/kernel/vm/dosvm_sb16.c`) points here.

## 10. Round 3: a client that ends inside its own IRQ handler (lead decision 1)

**Rule.** `dpmi_terminate` (`src/kernel/vm/dpmi.c`) already names a DPMI client that ends while a hardware-interrupt
record of its own is open: `[dpmi] exit_in_irq vm= client= irq= depth= isr= exceptions=` (fx-dosvm-beta1 §4: DOS/4GW's
report of a fault in Duke Nukem 3D's IRQ 7 path, then INT 21h/4Ch from inside the handler). The same loop now marks
the chain: `v->audio.abnormal_irq` = IRQ + 1 (the innermost such record). The outer EXEC return treats the mark as an
abnormal end whatever the termination type (DOS/4GW leaves with type 0) and resets the devices as in §7, with the same
guards. A launcher's own later return does not lose the mark: it is consumed only at the outer return.

**Record.** `[dosvm] audio reset cause=abnormal term=<0|1|2> irq=<n|-> mpu_uart=<0|1> sb_active=<0|1> vm= gen=`. `irq=`
is new: the IRQ whose handler the client ended in, `-` for a Ctrl-C or critical-error end. `abnormal_record` widened
to 16 bits (bits 8-12: IRQ + 1).

**What stays as it was.** No EOI is invented (the fx-dosvm-beta1 rule: VPICD keeps a VM's unacknowledged virtual IRQ in
service). Only DPMI clients are covered: the monitor has no record of a real-mode program's own IRQ handler, and
`exit_in_irq` exists only for DPMI clients. A real-mode program that ends inside its handler keeps the deferred rule.

**Host test.** `test_descent2_exit_in_irq` (`tests/host/dosvm_descent2_test.inc`): a DPMI client with the Sound Blaster
transfer running and the MPU-401 in UART mode takes IRQ 7 in its protected-mode handler. From inside the handler it
ends with INT 21h/4Ch (AX=4C01h). Then:

- the `[dpmi] exit_in_irq … irq=7` record is printed and the chain is marked (`abnormal_irq` = 8);
- at the outer EXEC return (type 0, errorlevel 1) the MPU-401 leaves UART mode, the transfer stops, `reset_pending`
  stays clear and the record reads `term=0 irq=7 mpu_uart=1 sb_active=1`;
- the next HMI start gets its ACK;
- nested inside a launcher (depth 2) the devices stay until the launcher's outer return, which resets them.

Built without the mark (scratch variant `noirq`, §12), the test fails with
`FAIL 374: v->audio.abnormal_irq == 8 && d2_running(v)`.

## 11. Round 3: HMI's MPU-401 poll loops retired in one exit (lead decision 2)

### The loops

`mpu401.com` (§1) has two loops that run to their count with an MPU-401 that has nothing at MIDI IN:

| Loop | Driver offset | Shape (`ndisasm -b 32`) | Count | Status read | Lean exits before (round 2) |
| --- | --- | --- | --- | --- | --- |
| Exit, loop 1 (DSR wait) | 01FEh | `in al,dx; and al,80h; jz rel32 (0F 84); loop` | ECX = 3FFFFh | BFh (UART, no ACK) | 262,143 |
| Start-up delay | 01A9h | `in al,dx; loop` | ECX = FFFFh | 3Fh (Enter UART's ACK pending) | 65,535 |

The near `jz` (0F 84 rel32) is not in fx-oplpoll's decoder, which admits short branches only.

### Rule (`src/kernel/vm/dosvm_mpu_poll.inc`, called from `lean_io`)

After a lean status read at an `IN AL,DX` of 331h (no prefix), one pass of the loop is executed on a scratch copy of
the registers with fx-oplpoll's decoder and executor (`dosvm_opl_poll.inc`) in a new MPU mode:

- **Admitted:** fx-oplpoll's register forms (MOV, INC/DEC, ADD/OR/AND/SUB/XOR/CMP/TEST, NOP), short Jcc/JMP,
  LOOP/LOOPE/LOOPNE, and (MPU mode only) the near Jcc `0F 80`-`0F 8F` with a rel16 or rel32 displacement by operand
  size, EIP masked to 16 bits with a 16-bit operand size (Intel SDM Vol. 2A, Jcc: "IF OperandSize = 16 THEN tempEIP :=
  tempEIP AND 0000FFFFH").
- **Refused:** any memory load (the PIT writes the BIOS tick at 40:6Ch as time is charged, `dosvm_bios_clock`), any
  OUT, any port other than 331h, an IN AL,imm8, a write to SP/ESP, prefixes other than one 66h, and everything
  fx-oplpoll refuses. The OPL route itself is unchanged: `mpu` is false there, so its decoder admits no near Jcc.

A run retires the remaining reads of the loop when all of these hold:

1. **Closure.** The pass returns to the same IN within 12 instructions (`DOSVM_OPL_POLL_GAP`).
2. **One counted LOOP.** The pass executes exactly one LOOP/LOOPE/LOOPNE. No other instruction reads or writes its
   count register: CX or ECX by the LOOP's address size, CL, CH, and JCXZ (SDM, LOOP/LOOPcc: "using the RCX, ECX or CX
   register as a counter (depending on whether address size is 64 bits, 32 bits, or 16 bits)"; "Flags Affected:
   None").
3. **Fixed point.** The pass arrives with every register, flag and EIP equal to those this exit's read started from,
   the count one lower. The count c at this boundary is at least 2.
4. **Witness.** The previous exit of this VM (the exit counter `perf.exits[0..4]` advanced by exactly one, so no host
   timer, host IRQ, fault or other exit came in between) was a lean status read at the same IN with the same answer,
   every register equal except the count (one higher), and equal arithmetic flags.
5. **Quiet.** The exit could return lean at this read's boundary (`opl_poll_quiet`: `lean_before` and `lean_quiet`),
   and IRQ 0 is masked at the virtual master PIC.
6. **The device agrees.** `dosvm_mpu_status_poll` confirms the MPU-401 answers the same byte (it does unless a write or
   data read changed the ACK).

Then the reads = min(c − 1, `DOSVM_MPU_POLL_MAX` = 100000h) are retired: the count drops by their number; nothing else
in the frame changes (AL, the flags and EIP are already those of the boundary after a read); `mpu_diag.rd[1]` grows by
their number; each is charged one ISA microsecond; in V86 `stats.insn[V86_IN]` grows by their number. The CPU then runs
the last pass natively and leaves the loop through the LOOP.

### Why the result is identical

- **Every later pass is the same pass.** Each pass starts from the same registers and flags (the fixed point, 3), and
  the count only decides the LOOP (2). With c ≥ 2 and at most c − 1 passes retired, the LOOP's count stays above zero
  after every retired decrement, so the LOOP stays taken. A LOOPE/LOOPNE also tests ZF, which the fixed point keeps
  constant. Every pass therefore executes the same instructions on the same values, and every read returns the same
  byte (6).
- **AF.** AND and TEST leave AF undefined (SDM, AND: "The state of the AF flag is undefined."; TEST: the same).
  fx-oplpoll never commits such a boundary. HMI's loop rewrites the flags with AND on every pass, so every boundary
  carries that AF. Here the scratch pass never decides AF: the fixed point compares every flag except the undefined
  ones, and the committed flags are the frame's own, which the CPU produced. The witness (4) proves that those flags
  are the ones every later pass leaves:
  - The native pass between the previous exit and this one ran the same instructions (the same path, because the
    registers other than the count and all arithmetic flags were equal, and its LOOP saw count c + 1 → c, taken).
  - It ran them on the same inputs, the count excepted, which only the LOOP reads.
  - It started from the same arithmetic flags, AF included, that each later pass starts from.
  - A deterministic CPU therefore leaves the same AF on every later pass as it left in this exit's frame.
- **Interrupt boundaries.** The reads are charged ISA time, and the PIT is the one interrupt source that time drives.
  IRQ 0 must be masked (5), so no request can become pending inside a run. Requests driven by wall time (keyboard,
  mouse, Sound Blaster blocks, network) arrive when the host delivers them. A run consumes no wall time, so they arrive
  as if the reads had been faster; they are not reordered against any read. A request already pending, and any other
  lean obligation, refuses the run at its start; `lean_after` tests the boundary after it.
- **Time: never early.** Each MPU-401 access, on every route, now charges its ISA microsecond to the PIT
  (`dosvm_pit_io_delay(v, 1)` in `mpu_byte`, as `dosvm_opl_io` does for every OPL access). A run charges exactly its
  reads (`dosvm_mpu_status_poll`). The guest's clock sees at least the time the reads take on an ISA card, never less
  (fx-port61's rule). On the trapped routes the charge changes nothing guest-visible, because an exit takes longer than
  1 µs of wall time and the PIT follows wall time (`dosvm_pit_sync`). Its cost is in the bench below.
  - **Consequence.** After HMI's exit the PIT has been charged about 262 ms that wall time has not spent, and it repays
    that lead over the next ~262 ms of wall time. IRQ 0 is masked while the driver runs, so at most the coalesced
    requests of `DOSVM_PIT_OWED_MAX` remain. On a real ISA card the loop takes that long in real time.
- **Bounded.** A run retires at most 100000h reads (about 1 s of ISA time). An endless poll, or a LOOP with a count of
  0 (2^32 passes, refused by c ≥ 2 anyway), returns to the guest between runs. Each later exit needs its own witness.

**Deviation from Windows 9x.** This is the same deviation fx-oplpoll records: a trapped port costs one VxD callback per
access there (`Install_IO_Handler`), and nothing batches the instructions after an IN. Here the guest-visible result
(registers, flags, EIP, MPU-401 state and counts, PIT time, interrupt boundaries) is that of the same reads, one exit
each.

### Host tests (`tests/host/dosvm_descent2_test.inc`)

`test_descent2_mpu_poll` runs each shape twice on the production monitor, with libcvx as the CPU between exits. The
test executes the near Jcc that libcvx lacks itself, with its own condition decoder, not the kernel's. The two routes
are:

- the reference: every exit ordinary (`g_need_resched`, the f3-14 control), one exit per read, as before;
- the lean route, `step` through `dosvm_trap`.

They are compared on registers, flags, EIP, MPU-401 `rd[]`/`wr[]` counts, UART and ACK state, PIT microseconds, clocks
and edges, V86 IN/OUT counts, and PIC IRR/ISR. The TSC is calibrated and frozen, so the PIT moves only by ISA time.

| Case | Reference exits | Lean exits | Runs | Reads retired |
| --- | ---: | ---: | ---: | ---: |
| PM32 HMI uninit: loop 1 (3FFFFh), reset, loop 2, data read | 262,146 | 6 | 1 | 262,140 |
| PM32 HMI init delay `in/loop` FFFFh after Enter UART, then the ACK read | 65,536 | 3 | 1 | 65,533 |
| V86 `in/and/jz rel16/loop`, CX 0800h, ECX upper half ABCDh kept | 2,048 | 3 | 1 | 2,045 |
| V86 `in/test/loopnz`, CX 1000h (TEST: AF undefined) | 4,096 | 3 | 1 | 4,093 |
| V86, a host timer exit between reads 2 and 3 | 2,048 | 4 | 1 | 2,044 |
| V86, IRQ 0 unmasked (refused) | 1,024 | 1,024 | 0 | 0 |
| V86, `inc bx` in the pass (no fixed point, refused) | 1,024 | 1,024 | 0 | 0 |
| V86, `cmp cx,100h; je` in the pass (count read, refused; ends at CX=100h) | 769 | 769 | 0 | 0 |

- **Final state.** In every case it is identical between the routes. Examples: the HMI uninit ends with EIP after the
  data read, AL=FFh, ECX=FFFFFh and `pit_us` 262,146, one ISA microsecond per MPU access. The init delay ends with
  AL=FEh (the ACK).
- **`test_descent2_mpu_poll_bound`.** 1,572,864 reads (ECX 180000h) take 4 exits and 2 runs (100000h, then the rest),
  with `rd[1]` +1,572,864, `pit_us` +1,572,864 and ECX 0 at the end.
- **`test_descent2_mpu_poll_refusals`.** TF, a V86 shadow, IRQ 0 unmasked, DR7 and the fx-tfleak return tracker each
  leave a witnessed frame and the counters unchanged. Without the condition, the same frame retires 9 reads.

### Bench (`tests/host/dosvm_exit_bench.c`, `mpupoll_bench`, -O2, fake trap transport)

The bench runs the whole loop as the driver does. Each exit goes through `cost_step` (offered to trap entry first),
with libcvx and the near Jcc between exits. The VM clock moves 97 cycles a TSC read, as in `exit_cost_bench`, so
`pit_us` also includes wall time. The before column is the same bench built from a scratch copy without the
`dosvm_mpu_poll` call (variant `nopoll`, §12).

| Case | Exits before → now | Reads retired now | Host instructions in exits before → now | Host TSC cycles in exits before → now |
| --- | --- | ---: | --- | --- |
| `pm_hmi_exit_loop` (262,143 reads) | 262,143 → 3 | 262,140 | 692,256,927 → 10,140 | 212,194,122 → 7,770 |
| `pm_hmi_init_delay` (65,535 reads) | 65,535 → 2 | 65,533 | 172,022,135 → 6,901 | 52,489,416 → 4,032 |

A lone status read (`exit_cost`, nothing to retire: the same site, the same count) costs more than in round 2:

| Case | Round 2 (variant without the charge and the run) | ISA charge only (`nopoll`) | Now |
| --- | --- | --- | --- |
| `rm_mpu_status_331` | 2,221 host instructions, 11 pages | 2,410, 12 pages | 2,491, 12 pages |
| `pm_mpu_status_331` | 2,434, 13 pages | 2,623, 14 pages | 2,704, 14 pages |

- **The ISA charge** costs 189 instructions and one VM page: `lean_after`'s PIT sync now applies a nonzero delay. The
  OPL status read already pays the same.
- **The witness** compares and records the read: 81 instructions. The count pre-filter keeps a lone read, repeated at
  one site with an unchanged count, from decoding anything. HMI's DRR poll before each MIDI byte is such a read.

**Expected T23 times.** These are estimates. The prices are fx-claude-exitcost's 2.5-5.24 ns per host instruction and
the measured lean port exit of 6.1-8.1 µs (§5).

| Path | Round 2 (lean, one exit per read) | Now |
| --- | --- | --- |
| HMI exit loop 1 | 1.6-2.1 s | 3 lean exits plus one run of about 2,600 host instructions: about 25-40 µs |
| HMI start-up delay | 0.40-0.53 s | 2 lean exits plus one run: about 20-30 µs |
| Each other MPU-401 access (MIDI bytes, DRR polls) | 6.1-8.1 µs | about 0.5-1.4 µs more (270 host instructions) |

Under QEMU TCG, HMI's MIDI exit drops from round 2's estimated 6-8 s to a few exits. The guest's PIT still sees the
ISA time of the reads (262 ms at exit, 65 ms at start-up).

### The class: DMX and Apogee stay one exit per read

The other games20 MPU-401 exits of §2 do not have HMI's shape. They were read again in the pinned binaries (read-only,
`ndisasm -b 32`), and both stay on round 2's lean route, one exit per read:

- **DMX** (DOOM.EXE 51F04h): `L: mov edx,[500h]; sub eax,eax; in al,dx; test al,80h; jz X; inc ebx; cmp ebx,7D00h;
  jl L`. Two rules refuse it: the port is reloaded from memory on every pass, and the counter is an INC/CMP pair, not
  a LOOP.
- **Apogee** (`MPU_Reset`, DUKE3D.EXE ED1D8h): it counts with `dec ecx` and tests the flags, and while DSR is clear it
  reads 330h in the same pass.

Their shutdown timeouts are bounded: 32,001 and 65,536 reads, about 0.20-0.26 s and 0.40-0.53 s on the T23 (§5). A
counter other than LOOP would need its own rule: the closing value of the count and of the flags it writes would have
to be computed. That is not part of this decision.

### Calibration run evidence (update of §4 and round 2's expectations)

- **Start-up.** `[vm-audio] vm=V gen=G mpu rd330=… wr330=0 rd331=65537 wr331=2 uart=1 cmd=ff.3f. data=-`.
  - The start-up delay is retired in one run, so the record (printed at the first ordinary exit after the 256th access)
    carries the whole count: 1 DSR read, 1 DRR read and 65,535 delay reads.
  - `rd330` is 1 or 2, depending on whether the delay's closing data read came first.
- **Exit.** `[dosvm] mpu reset mode=uart ack=0 vm=V gen=G polled=R/N`.
  - `polled=` is new: the runs and reads retired so far in this VM.
  - Expected: R = 2 and N close to 327,673 (65,533 + 262,140). A host timer exit between a loop's first reads delays
    its run by one exit and lowers N by one.
- **Return.** `[console] dosbox: program returned … early=0` within a second or two of the last key, instead of round
  2's estimated 6-8 s of MIDI exit.
- **If `polled=0/0`:** the runs were refused. Check `vm_perf_lean` (lean route reached?) and the IMR (`irq_wait`/`kbd`
  records).

## 12. Round 3: host results (lead decision 3)

All runs used the final sources and ran one at a time under `nice -n 19` (the report has the exact commands).

| Run | Result |
| --- | --- |
| `host_kernel_tests.sh --dosvm` | `SUMMARY dosvm: groups=24 failed=0`, 315 s (includes dosvm-default, dosvm-audio-cost, dosvm-exit) |
| `dosvm_test` (default) | `dosvm host tests: PASS (195608632 checks, max record 237 bytes)`, 75 s |
| `CIUKI_VM_MPU=descent2` | 20 PASS rows: round 1's two, round 2's three, round 3's 15 (exit_in_irq, 5 refusals, 8 shapes, the bound) |
| `CIUKI_VM_MPU=1`, `CIUKI_VM_AUDIO=1`, `CIUKI_VM_DUKE3DAUDIO=1`, `CIUKI_VM_ACC18_AUDIO=1`, `CIUKI_VM_EXCEPTIONS=1`, `CIUKI_VM_OPLPOLL=1` | PASS (OPL poll: 28 rows, `fx-oplpoll checks=231267`, unchanged by the MPU mode) |
| `dosvm_exit_bench` | PASS: `mpupoll_bench` 3 and 2 exits; `poll_bench` 330h/331h lean 20000/20000; `oplwrite_bench` bound PASS |
| `dos_calibrate.py validate` | `PASS: 20 step files, 580 verified steps; 15 install20 titles calibrated` |
| `tests/host/test_dos_calibrate.py` | `Ran 69 tests in 473.458s`, `OK` |
| i686 kernel compile, `build_kernel.py` CFLAGS (4 KiB frame limit) | all 60 `src/kernel/vm/*.c` units and the 3 probe units that include `dosvm_internal.h`: exit 0 |

Negative controls were built from scratch copies of the sources under `build/codex/descent2-var` (deleted afterwards),
so the worktree's sources were never edited:

| Variant | Result |
| --- | --- |
| Without the `dosvm_mpu_poll` call (`nopoll`) | `dosvm_test` fails `FAIL 539: counts` (`exits ref=262146 lean=262146`); the bench gives the before figures of §11 |
| Without the count-use rule (`nocount`) | `dosvm_test` fails `FAIL 539: same` on `cmp cx,100h; je`: the run carried the loop past CX=100h (ECX 0 against 100h, 1,024 reads against 769) |
| Without the exit_in_irq mark (`noirq`) | `dosvm_test` fails `FAIL 374: v->audio.abnormal_irq == 8 && d2_running(v)` |
| Without the ISA charge in `mpu_byte` (`nodelay`, bench only) | `rm_mpu_status_331` 2,221 and `pm_mpu_status_331` 2,434 host instructions, round 2's figures |

No public ABI or SDK header changed, and no app or SDK C file changed.
