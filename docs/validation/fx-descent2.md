# fx-descent2: Descent II exit at the MPU-401 (beta item 5)

- **Directive:** `docs/directives/fx-descent2.md` (2026-11-23).
- **Defect:** fx-gamecal D1 (`docs/validation/fx-gamecal.md`, runs `556883af` and `569305d5` on beta-img16 `efc55365…`). After the order screen, Descent II blanks the screen and spins on MPU status port 0331h with `imr=fffd`. The runner's 120 s `returned` step expires.
- **Result:** the exact driver code was identified by disassembly. The device rule that ends its exit loop is the fx-mpuuart rule already on `main` (`a0bfa2e83`, after beta-img16 was built): a reset in UART mode returns no ACK. The Roland reference now confirms that rule word for word (below). A host test replays the driver instruction by instruction and fails on the code before fx-mpuuart. The same class (DMX, Apogee Sound System, AWE32) was audited and replayed. No kernel source changed in this round.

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
