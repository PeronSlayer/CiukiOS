# fx-dosaudioidle: a DOS VM's audio source keeps the transport running after the game quits

- **Written:** 2026-11-03 09:15 by the lead. Implementer: `fx-implementer` (Claude Opus), because Codex is out of usage until 4 November.
- **Worktree:** `/home/peronslayer/Desktop/CiukiOS-wt-fx-dosaudioidle`, branch `wt/fx-dosaudioidle` from `wt/beta-img15` (`9ac674b5c`).

## Evidence

The fx-bioquiet rerun of `acc-install-biomenace` ran on std `967da7d1` (beta-img14). The serial log, read-only, is `/home/peronslayer/Desktop/CiukiOS-wt-fx-bioquiet/build/test-runs/acc-t23/04bd83ef/serial.log`.

| Line | Record | What it shows |
| --- | --- | --- |
| 1146 / 1205 | `start` … `idle-stop … sources=0` | `INSTALL.EXE` and the sound setup: the DOS VM's source stops when it falls silent. |
| 1218–1226 | `[dosvm-window] video … 320x200 text=0` | The game starts: `start`, `source-stop`, `start` again (`task=dosvm`). |
| 1247–1624 | `transport running … sources=1` | The game is playing. |
| 1647 | `[dosvm-window] video … 640x400 text=1` | The game has quit to the `C:\GAME\BIOMEN>` prompt. |
| 1655 onward | `transport running … sources=1` | Continues for the rest of the run (20 records in all). No `idle-stop` ever follows. |

The fx-bioquiet report says the same happens on beta-img12. On real hardware this keeps the AC'97 DMA and the refill task running, about 469 periods per record, at a silent prompt for as long as the DOS window stays open. That costs CPU and lowers the guest's share at the prompt.

## Scope

1. **Find why the DOS VM's mixer source stays active** after the game quits, when it went idle after `INSTALL.EXE`. Candidates:
   - OPL voices left keyed on, or envelopes that never reach silence in the emulator;
   - an SB16 DMA or auto-init state left armed by the game's exit without a DSP reset;
   - an idle rule that looks at register state instead of the generated samples.
2. **Fix it**, following how the Windows 98 VxD / sound driver model releases a wave or synth stream:
   - a source that produces digital silence for a bounded time releases the transport;
   - the next real sound restarts it with no audible gap or click;
   - a game that keeps a note sounding at its prompt (a held tone) keeps playing.

   Research the relevant SB16/OPL3 behaviour (DSP reset, the auto-init stop commands, OPL key-off and the release envelope) from the original documentation. Cite it in `docs/validation/fx-dosaudioidle.md`.
3. **Audit every audio source class for the same defect:** native mixer clients, Win32 waveOut / DirectSound, the CD audio player and MIDI.
4. **Tests** (`nice -n 19`):
   - a host test where a DOS VM plays SB DMA plus OPL, then quits leaving its state as Bio Menace does: the transport idle-stops within the bound and restarts on new sound;
   - the dosvm / audio host suites;
   - `scripts/test/host_kernel_tests.sh`;
   - H57 `--deice`.

## Rules

Those of the `fx-implementer` agent. The report goes to `build/codex/fx-dosaudioidle-report.md`.
