# fx-mpuuart: MPU-401 reset and UART command handshake

## Research and implementation decision

Research checked on 2026-11-03, before implementation. The existing device in
`src/kernel/vm/dosvm_sb16.c` has a UART MIDI output path and a minimal command
handshake; it does not implement an intelligent sequencer.

- [Roland MPU-401 Technical Reference Manual, CPU 1.5A/manual 1.5](https://www.manualslib.com/manual/3563183/Roland-Mpu-401.html),
  pages 9, 15 and 24: host handshaking, command acknowledgement, system reset
  and direct access to the MIDI bus in UART mode. The
  [Roland-hosted scanned edition](https://cdn.roland.com/assets/media/pdf/MPU-401_OM.pdf)
  was located, but its page images were unavailable through the research
  tool. The readable mirror supplies these general semantics; the precise
  UART reset ACK exception below is corroborated by a vendor datasheet and
  upstream implementations rather than claimed from unreadable scans.
- [SMSC/Microchip LPC47M112 datasheet](https://ww1.microchip.com/downloads/en/DeviceDoc/00002516A.pdf),
  sections 10.2 and 10.3, especially 10.3.2–10.3.4 (page 72): reset clears
  receive state and leaves UART mode. It acknowledges only when issued
  outside UART mode. Enter-UART acknowledges outside UART mode and is
  ignored inside it. Other commands are ignored by this compatible UART
  command controller. An ACK appears as data at base+0.
- [DOSBox Staging MPU implementation](https://github.com/dosbox-staging/dosbox-staging/blob/main/src/hardware/audio/mpu401.cpp),
  `MPU401_WriteCommand`, `MPU401_Reset`, `MPU401_ReadStatus` and
  `MPU401_ReadData`: reset issued in UART mode returns without queuing an
  ACK; other commands in UART mode return immediately. A reset on an
  intelligent-capable device restores intelligent mode, whereas a device
  configured UART-only stays UART. Status bit 7 tracks the receive queue;
  bit 6 tracks a deferred command. Empty reads default to FEh in DOSBox.
- [DOSBox-X MPU implementation](https://github.com/joncampbell123/dosbox-x/blob/master/src/hardware/mpu401.cpp),
  the same four functions: corroborates those command/status rules.

The compatibility fix uses the existing command-mode flag: capture the mode
**before** reset, replace any outstanding ACK with `!uart`, then leave UART
mode. Repeated 3Fh while in UART mode has no effect, including on a pending
ACK. Unknown intelligent commands continue to receive no fabricated reply.
This does not introduce an intelligent sequencer or DOSBox's deferred reset
timing. MIDI writes still reach the existing synthesizer even before 3Fh,
preserving the HMI/Descent II behavior established by fx-mpurec.

| Operation | Mode afterwards | ACK available | Status at 0331h | Read at 0330h |
| --- | --- | --- | --- | --- |
| Initial state | Command (minimal intelligent handshake) | No | BFh | FFh placeholder |
| FFh in command mode | Command | Yes | 3Fh until data read | FEh, consumes ACK |
| 3Fh in command mode | UART | Yes | 3Fh until data read | FEh, consumes ACK |
| 3Fh/other command in UART | UART | Unchanged | Unchanged | Pending ACK or empty placeholder |
| FFh in UART | Command | No; old ACK discarded | BFh | FFh placeholder |
| FFh again in command mode | Command | Yes | 3Fh until data read | FEh, consumes ACK |

DSR is active-low bit 7 (MPU has a byte for the host). DRR is active-low bit
6 (MPU can accept a host write). DRR stays clear in this synchronous device;
status reads do not consume ACKs. Only reading data consumes an ACK. Reading
an empty hardware receive register is not a valid input protocol: poll DSR
first. CiukiOS retains its FFh empty-read placeholder; DOSBox's FEh empty
default is not a queued ACK and does not make its DSR bit clear.

## Reset evidence

Port emulation sets one pending diagnostic bit for each pre-reset mode.
The VM worker emits `[dosvm] mpu reset mode=uart|intelligent ack=0|1` with
VM id/generation, even on an ordinary boot and after MIDI notes. It shares
the existing 100 ms audio-log interval and guest-interrupt/host-IF guards.
Repeated resets of the same mode coalesce until emission; there is no
lifetime budget that startup probing can exhaust before shutdown. UART
reset evidence takes priority over a pending command-mode reset record.

## Verification and remaining evidence

All DOS and DPMI guests reach the same per-VM MPU port handler. There is no
game-specific fix. The host matrix covers command-mode startup, UART output,
UART shutdown, a second command-mode reset and UART re-entry, outstanding
ACK replacement, independent AdLib voices/registers and a separate VM.

- **Duke Nukem 3D / Apogee AudioLib:** the released
  [`MPU401.C`](https://github.com/videogamepreservation/dukenukem3d/blob/master/audiolib/SOURCE/MPU401.C)
  polls DRR before writes, polls DSR and consumes FEh during `MPU_Reset`
  and `MPU_EnterUART`. `MPU_Init` retries reset up to four times. A reset
  inherited from UART therefore times out once and its next reset can
  acknowledge in command mode. Normal startup and re-entry remain supported.
- **DOOM-engine titles:** command/status behavior is shared with these
  guests. The public [id Software source release note](https://github.com/id-Software/DOOM/blob/master/README.TXT)
  explains why the DOS sound library was omitted; Linux sound code is not
  evidence of the proprietary DOS MPU sequence. Host startup/restart and
  MIDI rendering checks cover the interface; existing DMX-style DSP/OPL
  replays exercise sound effects separately. Original DOOM/Heretic/Hexen
  General MIDI startup/music/exit still require the lead's game runs.
- **Windows MIDI:** `sdk/win32/audio/midi.c` routes to the native synthesizer
  or `/dev/audio` through `AUDIO_MIDI_WRITE`; the latter uses
  `src/kernel/audio/midi.c`. Neither path uses DOS VM MPU command/status
  ports. Both share the MIDI parser implementation, which this change does
  not modify. A Windows application running inside a DOS VM and accessing
  0330h/0331h directly would use the same corrected per-VM port handler.
  The local Windows 98 Resource Kit, chapter 12, `wrkc12_5.htm`, separates
  Windows MIDI driver/MCI configuration from DOS card tests; it does not
  specify the UART reset ACK exception.

Descent II's actual shutdown and the reset mode at that point remain for
the lead's QEMU exploration; no game run is claimed here. The earlier HMI
evidence includes MIDI output without a preceding observed 3Fh. Direct
data output deliberately does not invent a mode change: if the next exit
record says `mode=intelligent ack=1`, this UART-reset hypothesis does not
explain that reset, and the lead must inspect the actual command sequence.
The diagnostic coalesces by pre-reset mode rather than preserving command
order or total counts, and an already stopped VM does not drain audio logs.

### Host results

Executed sequentially with `nice -n 19`, ASan/UBSan and the repository's
default leak detection intact:

| Command | Result |
| --- | --- |
| `nice -n 19 env CIUKI_VM_MPU=reset bash scripts/test/host_kernel_tests.sh --dosvm-audio` | Setup passes; both new regression checks print PASS. Exit 1 at LeakSanitizer shutdown. |
| `nice -n 19 env CIUKI_VM_MPU=1 build/host/dosvm_test` | Four PASS rows: exit sequence, logging, existing MPU protocol and MIDI renderer. Exit 1 at LeakSanitizer shutdown. |
| `nice -n 19 bash scripts/test/host_kernel_tests.sh --dosvm-audio` | Setup passes; all three audio functions complete, producing 33 functional PASS rows. Exit 1 at LeakSanitizer shutdown (`groups=2 failed=1`). |

The failure is `LeakSanitizer has encountered a fatal error`, followed by
its ptrace/`ptrace_scope` hints in this restricted sandbox. No assertion,
ASan memory-access or UBSan diagnostic precedes it. These are functional
results, **not green sanitizer runs**; the lead must rerun outside this
restriction. Leak detection was never disabled or suppressed.

The changed SB16 translation unit also compiles cleanly for the production
i686 target with the canonical warning, stack, freestanding and integer-only
flags. `bash -n scripts/test/host_kernel_tests.sh` and `git diff --check`
pass. No public ABI/SDK header changed and no code was vendored. No QEMU,
systemd scope or image build was run.
