# fx-gameport: empty game port and polling exit costs

Directive: `docs/directives/fx-gameport.md`. Host evidence only; no guest boot,
QEMU, canonical image or physical startup qualification is claimed here.

## Sources and behavior

- The pinned [Episode One archive](https://www.gamers.org/pub/mirrors/ftp.3drealms.com/share/1bio11.zip)
  is selected by `scripts/test/dos_games.py`, `config/dos-titles.json` and
  `tests/dos-titles/install20.json`. Archive size 717127, SHA-256
  `3c5e4e5774b13f2d233b9b532cd34b5708b8fcec14b27824b75d16563298b719`.
  Its executable is research/test input only, never a tracked fixture.
- [Keen Dreams released input manager](https://github.com/keendreams/keen/blob/master/id_in.c),
  `IN_Startup`, `INL_StartJoy`, `IN_GetJoyAbs` (the source's spelling of the
  directive's `INL_GetJoyAbs`): check both sticks, measure with virtual CLI,
  bound the loop at 5000 reads, reject zero or values above 4990.
- [id Software's Wolf3D input manager](https://github.com/id-Software/wolf3d/blob/master/WOLFSRC/ID_IN.C)
  has the same bound, rejection and startup sequence.
- [id Software's Wolf3D sound manager](https://github.com/id-Software/wolf3d/blob/master/WOLFSRC/ID_SD.C)
  owns the timer ISR used for game timing. This is distinct from the input
  manager's instruction countdown; joystick detection does not require IRQ0.
- [DOSBox Staging upstream joystick model](https://github.com/dosbox-staging/dosbox-staging/blob/main/src/hardware/input/joystick.cpp),
  `read_p201`/`read_p201_timed`: start with FFh, clear axes/buttons only for an
  enabled device. Disabled axes stay high regardless of timer progress.
- [Intel 8254 datasheet, order 231164-005](https://www.scs.stanford.edu/10wi-cs140/pintos/specs/8254.pdf):
  a count latch freezes the readable count; subsequent reads consume the
  programmed byte sequence. Polling must not reprogram or stop the timer.
- Windows 98 Resource Kit, read-only local `build/rskt/wrkc28_3.htm`,
  “Legacy Virtualization Drivers”, and `wrkc30_3.htm`, “Human Interface
  Devices”: legacy game-port requests from DOS VMs can be trapped and routed
  through HID/Joyhid/Vjoyd. This is Windows 9x V86 behavior, not NTVDM.
- [UNLZEXE upstream decompression algorithm](https://github.com/mywave82/unlzexe/blob/master/unlzexe.c),
  `unpack`/`getbit`: consulted to inspect the LZ91 executable locally. No
  decompressor or game code is vendored by this change.

## Binary finding and decision

Unpacking the verified SHR member and its LZ91 load module produces 221856
bytes, SHA-256 `adaf923ae6cc31786472c13cb91013abaffb1c0382c011c333ad06e66d4e3cea`.
Load-module offsets 16314h–1633Fh contain the game-port trigger/read sequence,
BP=1388h, DEC BP/JZ and an axis-test back branch. Both axes staying high
therefore produce 4999 counts and return after 5000 loop reads, plus one
initial read and one trigger write. The nearby button routine at 1652Bh
reads the upper bits; FFh means no button pressed. No PIT read occurs in the
axis loop. A separate button-debounce routine at 16552h waits for the game
clock in memory, not for axis discharge.

The binary's `INL_StartJoy` equivalent at 1673Eh rejects zero or counts above
137Eh; its `IN_Startup` equivalent at 16870h tries exactly two sticks and
then marks input initialization complete. The timer programming routine at
19DE1h writes control 36h to 43h and the divisor's low/high bytes to 40h.
The sound timer handlers at 1A4C9h/1A51Bh increment the 32-bit game clock at
DS:D3B4h (carry into D3B6h). Those interrupt-driven waits are distinct from
the BP-counted axis loop.

The existing f1-113 RC model already returns FFh when no source is attached,
including stale generations. Do not fake a discharge or attach an imaginary
stick. Keep its connected-device RC deadlines and its per-I/O minimum clock
progress unchanged. Never advance or reprogram PIT just to escape detection.

201h was excluded from `lean_port` and `io_hot_port`, so every poll paid the
ordinary monitor tail. Add byte 201h to those paths, preserving the device
handler/registry and all interrupt, debugger, shadow and scheduling gates.
Use the existing authoritative PIC model directly on hot byte cycles and
reuse hot dispatch for cycles following a PIT latch inside an existing
bounded burst. Keep PIC polling acknowledgement, cascade, ICW reset and all
PIT latch state machines unchanged.

This finding establishes a finite axis loop and removes excess exit overhead.
It does **not** establish why the calibrated whole game remained at its
startup screen for 17 minutes. Two sticks require only 10004 such I/O cycles;
the original whole-game stall must be rechecked by the lead and, if it
persists, sampled at CS:IP with BP and the memory clock/IRQ state. Likewise,
aggregate PIC/PIT percentages alone cannot establish Cosmo's actual access
sequence or predict its complete startup time.

A local host replay also executed the verified executable's actual inner
loop (16326h–1633Eh), read from an ignored file at runtime. Both sticks
returned 4999 counts after 5000 reads with BP=0 and no PIT progress, on both
the original `dfc94cd90` production sources and this change. The extracted
bytes and research executables are not tracked fixtures.

## Verification boundary

`tests/host/dosvm_gameport_test.inc` executes an independently written bounded
poll through the production V86 and PM monitor, using the host CPU model for
native instructions. It checks FFh, exactly 5000 polls, 5002 lean exits,
completion even with frozen PIT, registry replacement and width/scheduling
refusal. Existing joystick tests cover actual HID/analog snapshots and RC.
The PIC differential covers all 256 byte values on both controllers' command
and data ports, reads and writes, including poll side effects.

`tests/host/dosvm_exit_bench.c` prints byte-port exit costs, lean counts and
exits per thread CPU second, plus PIT latch/two-read and PIC EOI costs.
These measure production C paths with fake trap transport on this host;
CPU ring transitions, real IRET, QEMU and hardware costs are excluded.
Exact commands, results, sanitizer limitations and before/after figures are
recorded in the worktree's `build/codex/fx-gameport-report.md`.
