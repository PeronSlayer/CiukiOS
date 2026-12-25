# CiukiDOS Sound Blaster 16 on IRQ 5 (fx-sbirq5)

Owner decision 2026-11-29 14:01: the emulated Sound Blaster 16 of the DOS VM moves from
IRQ 7 to IRQ 5, the Creative factory setting and Windows' SB16 factory configuration.
CiukiDOS exports `BLASTER=A220 I5 D1 H5 T6` from this update on.
Directive: `docs/directives/fx-sbirq5.md`. Host evidence only; the QEMU cases the lead
must re-run are at the end.

## Sources

- Creative Labs, *Sound Blaster Series Hardware Programming Guide*
  ([PDF](https://www.phatcode.net/res/243/files/sbhwpg.pdf)): p. 2-6/2-7, mixer register
  80h selects IRQ 2/5/7/10 one bit at a time (bit 1 = IRQ 5, bit 2 = IRQ 7); p. 5-6, the
  SB16's single shared interrupt line has "possible IRQ lines at 2, 5, 7 and 10, with a
  factory default of 5"; Appendix A, 220h is the factory base.
- Windows 95 family `wave.inf`, `*PNPB003` "Sound Blaster 16 compatible": factory
  configuration `IRQConfig=5`, `DMAConfig=1`, `DMAConfig=5`, I/O 220h/330h/388h
  (citation and the copy used: `docs/validation/fx-dukeirq.md`, "Factory defaults").
- Windows 98 Resource Kit text (`build/rskt`, chapters on hardware conflicts and sound
  cards): a sound card's resources must not conflict with other devices; the text does not
  give the SB16 numbers, so the INF above is the source for Windows' factory setting.
- The device-line model that makes a card on IRQ 5 behave like a card on IRQ 5 (a request
  follows the device line; a title configured for another IRQ gets nothing): Intel 8259A
  data sheet pp. 15-18; Windows 95 DDK VPICD (`VPICD_Set_Int_Request`,
  `VPICD_Clear_Int_Request`); `docs/validation/fx-dukeirq.md`.
- ECP/EPP register set (Config B `intrLine` encoding): `docs/validation/fx-bc-dos.md`,
  "Final upstream register review".

## What changed

| Place | Change |
| --- | --- |
| `src/kernel/vm/dosvm_audio_state.h` | `DOSVM_SB_IRQ` 7 -> 5. `audio_device_init` loads it into `sb.irq`; mixer 80h reads back `sb_irq_bits(5)` = 02h (IRQ-select bit 1), 81h stays 22h (DMA 1 + 5). 80h writes with bit 2 (IRQ 7), bit 3 (IRQ 10) or bit 0 (IRQ 2) still move the card, as on a real SB16. |
| `src/kernel/vm/dosvm_sb16.c` | The attach record `[vm-audio] ... irq=%u` prints the card's IRQ (was a literal 7). |
| `src/kernel/vm/dosvm_lpt.c` | LPT2 no longer owns IRQ 5 (see the map below): it raises nothing and its ECP Config B reads 00h. LPT1/LPT3 keep IRQ 7. |
| `src/kernel/probes/f3_probes_audio_state.c` | The VMAUDIO detection probe expects `irq 5`, mixer 80h = 02h, and the witness VM on IRQ 5. |
| `src/probes/dos/{vm_audio,vm_play,area_dos}.asm` | BLASTER parsing defaults (no `BLASTER`) are IRQ 5. |
| `src/probes/vm/{dev_test,guest_io,vmschild}.asm` | The guest SB tests hook INT 0Dh and unmask IRQ 5. |
| `scripts/dos_conformance.py` `AUTO` | `SET BLASTER=A220 I5 D1 H5 T6` in `FDAUTO.BAT` (the unified guest derives its file from it, `scripts/unified_dos.py fork_auto`). |
| `scripts/build_games_disk.py` | Warcraft II `DIG.INI`/`MDI.INI` `IRQ 5`; Duke Nukem 3D's launcher no longer restores IRQ 7 (`DUKE3D.CFG` already said `BlasterInterrupt = 5`). |
| `scripts/test/dos_fixtures.py` | DOOM `CIUKI.CFG` `snd_sbirq 5`. |
| `tests/dos-titles/{tracked,install20}.json`, `calibrate/*.json`, `tests/suites/acc-t23.json` | Title plans with `audio.irq` 7 -> 5 (14 titles); the typed `SET BLASTER=...` line is `I5`; promoted-step identities recomputed; `acc-t23.json` regenerated (`dos_games.py write-cases`). |
| `apps/accessories/help_topics.c`, `po/it.po`, `config/vm-window/README.TXT`, `docs/` | User-facing text says IRQ 5. |

Not changed on purpose, and why:

- `src/com/{sb16init,audiotst,audiokey,sbeminit,doomsb}.asm`, `src/probes/doomsfx`,
  `src/probes/pmirqsb`, `scripts/build_full.sh` and `scripts/qemu_run_full*.sh`: they belong
  to the 0.8 line (`make legacy-*`) that drives a physical or QEMU-ISA Sound Blaster, not
  the VM's model, and the two probes program mixer 80h themselves.
- `docs/validation/*`, `docs/directives/*` and `dev_diary/`: dated records of what was true
  then.
- `DUKESB.COM` stays installed: the generated launcher still runs `DUKESB.COM 5`, now an
  idempotent selection, and a launcher written before this update (which ends with
  `DUKESB.COM 7`) keeps working.

## Virtual PIC map of the DOS VM

Every source below is a model that raises an IRQ in `src/kernel/vm`; nothing else does.

| IRQ | Vector | Source | Kind |
| --- | --- | --- | --- |
| 0 | 08h | PIT channel 0 (`dosvm_pit.c`) | pulse |
| 1 | 09h | 8042 keyboard OBF (`dosvm_kbd.c`); the AUX port is absent, INT 33h is the mouse | level |
| 2 | 0Ah | cascade; no device. Mixer 80h bit 0 ("IRQ 2") would drive this line | - |
| 3 | 0Bh | virtual NE2000 (`DOSVM_NE2000_IRQ`) and COM2/COM4 16550 (`dosvm_uart.c`) | level, wired-OR; `dosvm_network_irq_available` refuses the NE2000 while an active UART or the SB owns it |
| 4 | 0Ch | COM1/COM3 16550 | level |
| **5** | **0Dh** | **SB16 DSP (8-bit, 16-bit, SB-MIDI causes in mixer 82h), factory default** | level |
| 6 | 0Eh | 82077AA floppy controller (`dosvm_floppy.c`) | level |
| 7 | 0Fh | LPT1 and LPT3 ECP/ACK interrupts and LPT1's ECP DMA3 terminal count (`dosvm_lpt.c`, `dosvm_print.c`) | pulse |
| 8-9, 11-15 | 70h-77h | none: the RTC reports "no interrupts" (register 0Bh), there is no IDE/AUX/FPU interrupt model | - |
| 10 | 72h | SB16 only when a title selects it through mixer 80h bit 3 | level |

- **Moved off 7.** The old default shared IRQ 7 with LPT1, the printer that DOS programs
  use; with the card on 5 the two no longer meet.
- **LPT2 was the only collision.** The ECP model advertised LPT2 on IRQ 5 (Config B 38h)
  and raised it for its service threshold and an enabled SPP ACK. A pulse from LPT2 and
  the card's level request on one IR line is the conflict Creative documents for a real PC
  with an ECP LPT2 and an SB16 both on 5. The decision (a design choice of this change, to be
  confirmed by the owner; no Windows source is claimed for it): the port runs polled, as any ECP
  port does when its interrupt line is not wired. LPT2 now
  reports `intrLine` 0 (Config B 00h), still sets ECR bit 2 (service flag, readable by a
  polling driver) and raises no IRQ. LPT1 (Config B 0Bh: IRQ 7, DMA 3) and LPT3 (08h) are
  unchanged. The physical-port engine (`src/kernel/drivers/lpt.c`) is host-side and
  unrelated.
- **MPU-401 (330h)** has no interrupt: the virtual MPU has no MIDI input path, so mixer 82h
  bit 2 stays clear (`docs/validation/fx-dukeirq.md`, item 3).
- **CD audio** (MSCDEX, INT 2Fh, `dosvm_cdaudio.c`) has no IRQ.
- **PIC-level safety net.** Even if a title shares IRQ 5 with something it brought itself,
  the SB16 line is a wired-OR level source (`dosvm_irq_line`), so a second source adds no
  edge and withdrawing one keeps the line high until the last source drops.

## What users must do (installed systems)

The update never rewrites a user's files. What follows is what changes for them; the same
text is in the release notes (English and Italian).

1. Games that read `BLASTER` (most of them; the SETUP programs that autodetect) need nothing.
   `FDAUTO.BAT` is one of the boot scripts `dos_save_store.c::save_runtime_file` classifies as
   belonging to the installation, so the private `C:` receives the new `BLASTER=A220 I5 D1 H5
   T6` with the new image and games started afterwards see IRQ 5. A user who edited
   `FDAUTO.BAT` or a PIF's AUTOEXEC lines to set `BLASTER` by hand must change `I7` to `I5`
   there.
2. A game configured for IRQ 5 (the Creative and Windows default; Duke Nukem 3D's own
   `BlasterInterrupt = 5`) works now, with no change.
3. A game whose saved configuration says IRQ 7 (written by SETUP while the VM was on 7: Apogee
   and id Software setup programs, Miles `DIG.INI`/`MDI.INI`, DOOM `snd_sbirq 7`, a game's
   `*.CFG` with `BlasterInterrupt = 7`) now gets no interrupt: as on a real SB16 jumpered to 5,
   it plays silence, fails its sound test or stays waiting. The user runs the game's SETUP again
   and picks Sound Blaster 16 at port 220, IRQ 5, DMA 1 (high DMA 5), or edits the file to 5.
   DMX-based setups (DOOM, Heretic, Hexen) open their IRQ list with the factory value
   highlighted: choose 5.
4. The files CiukiOS generates itself (Warcraft II `DIG.INI`/`MDI.INI`, DOOM `CIUKI.CFG`, Duke
   `DUKE3D.BAT`) are regenerated by the new games image; a copy the user changed is theirs and
   keeps the old value until edited.

## Host tests

- `tests/host/dosvm_sbirq5_test.inc` (`CIUKI_VM_SBIRQ5`, part of `dosvm_test`): the DSP
  interrupt arrives on IRQ 5 (IRR bit 5, vector 0Dh) and on the IRQ mixer 80h selects; mixer
  80h reads 02h after a reset of the VM; an Apogee-style init (`BlasterInterrupt` 5: ACK, DSP
  version, IRQ 5 unmasked, 0Dh handler, auto-init DMA) completes and counts blocks; a title
  configured for 7 (IRQ 7 unmasked, 0Fh handler) gets no interrupt and the card's request
  waits in IRR 5, then moves to IRQ 7 when the title itself selects it through 80h; LPT2's
  service threshold and ACK raise no IRQ 5.
- The BLASTER text the VM exports is `scripts/dos_conformance.py AUTO`; the BLASTER parse the
  DOS probes and the VM's diagnostic print do is exercised by `dosvm_game_audio_test.inc`
  (`I5`).
- Existing `dosvm`, audio, LPT, title, calibration and games-disk suites updated to the new
  default (list in `build/codex/sbirq5-report.md`).

## Pinned installed trees of the DOS title battery (fx-irq5fix)

The `acc-dos-*`, `acc-ipx-*` and DOS VESA cases do not install their games: they stage the
pinned installed trees of `tests/dos-titles/games20.json`, measured while the card was on
IRQ 7. Ten of them saved IRQ 7 in their own SETUP output (duke3d, shadowwarrior, doom,
heretic, hexen, rott, descent, descent2, raptor, terminal), so on the IRQ 5 card they behave
as item 3 above (upd12y `acc-dos-duke3d`: Duke opened IR7, the card's request waited masked
on IR5, exit code 1). `scripts/test/dos_games.py factory_sb_irq` gives the private staged
copy `DOSVM_SB_IRQ` in each SETUP's own field, the edit item 3 tells users to make; the pins
stay as measured. Root cause, the per-title fields and sources, the IR5 audit and the
protected-mode host tests: `docs/validation/fx-irq5fix.md`.

## QEMU acceptance cases for the lead

Re-run, on the image with this change, every title with Sound Blaster audio (the 15 promoted
installer plans and the gameplay cases of `acc-t23`: doom, quake, wolf3d, rott, keen4, duke3d,
heretic, hexen, descent, descent2, shadowwarrior, wacky, cosmo, duke2, raptor, hocus, biomenace,
blakestone, terminal, jazz, plus Warcraft II and the Duke launcher on the games disk), and
re-calibrate the installer plans: the promoted records keep the captures of the former IRQ 7
image (`image_sha256` unchanged), only their typed `BLASTER` line and identity changed. The
cases whose SETUP step text still says "IRQ 7" (descent, descent2, doom, duke3d, heretic, hexen,
rott, shadowwarrior: recorded screen observations) are the ones most likely to need a different
key (an IRQ list highlighted on 7 by the setup itself). Duke Nukem 3D's own Setup sequence of
`docs/validation/fx-dukeirq.md`: Sound Setup -> Sound Blaster with IRQ 5 -> "Test Digital Sound
Device" now plays the sample (no DOS/4GW 2002); the same test with IRQ 7 fails to hear the
interrupt without taking the extender down.
