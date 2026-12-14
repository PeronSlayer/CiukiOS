# fx-irq5fix: Duke Nukem 3D gets no Sound Blaster interrupt on IRQ 5 (upd12y acc-dos-duke3d)

Directive: `docs/directives/fx-irq5fix.md`. Host evidence only; the QEMU cases the lead
must re-run are at the end.

## Report and evidence

The upd12y candidate (fx-sbirq5: the VM's SB16 on its factory IRQ 5) fails `acc-dos-duke3d`:
the game ends before graphics. Records of the run (`build/codex/duke3d-irq5-serial.log`,
`gen=6772`):

| Record | Meaning |
| --- | --- |
| `[dosvm] kbd ... irr=00 isr=00 imr=f8` (before the game) | The VM's PIC: IR0-IR2 open, IR3-IR7 masked |
| `[vm-audio] vm=1 gen=6772 attach=0 base=220 irq=5 dma=1,5 dsp=4.05` | The card is on IRQ 5 |
| `[vm-audio] play_dma=1 hz=11000 units=512`, `lifecycle=first-irq ... causes=1` | Apogee's playback test started; the DSP raised its first request |
| `[dosvm] irq_wait ... ms=1761 irq=5 cause=1 vif=0 pm=1 ... pc=00c7:00000cbf ax=2c00 irr=0020 isr=0000 imr=ff78` | IR5 requested and masked; the game polls the DOS clock (INT 21h AH=2Ch) |
| `[dpmi] exit vm=1 client=1 mode=pm int=21 ax=4c01 code=01` | The game exits with code 1 |

The master IMR went from F8h to **78h**: the guest opened **IR7**, not IR5. Apogee's
`BLASTER_EnableInterrupt` computes `mask = inp(0x21) & ~(1 << Irq)`: with `Irq` 7 that is
F8h & 7Fh = 78h; with `Irq` 5 it would be D8h. Nothing in the VMM wrote that mask: the game
was configured for IRQ 7.

## Root cause

`acc-dos-duke3d` does not run the games-disk Duke (`scripts/build_games_disk.py
duke3d_files`, whose `DUKE3D.CFG` says `BlasterInterrupt = 5`, the directive's premise). It
stages the **pinned installed tree** of the fx-games20 battery: `scripts/test/dos_games.py
stage()` copies `tests/dos-titles/games20.json` `installed` (cache
`build/downloads/dos-titles/duke3d-installed`) to the private overlay, and `G20RUN.BAT`
copies it to `C:\GAME\DUKE3D`. That tree's `DUKE3D.CFG` (SHA-256 `948787714f05...c51a`) says

```
BlasterAddress = 0x220
BlasterType = 6
BlasterInterrupt = 7
```

because it was measured by running the original `SETUP.EXE` while the VM exported
`BLASTER=A220 I7 ...` (the calibration plan's own observation, `tests/dos-titles/calibrate/
duke3d.json` sound-setup-8: "Sound Blaster Configuration (0x220, SB16/AWE32, IRQ 7, DMA 1/5)").
fx-sbirq5 moved the card and the BLASTER text to 5 and updated the plans' typed `SET BLASTER`
line, but the pinned installed trees still carry each SETUP's IRQ 7.

Duke reads that key (`CONFIG.C`: `SCRIPT_GetNumber(scripthandle, "Sound Setup",
"BlasterInterrupt", &dummy); BlasterConfig.Interrupt = dummy;`) and passes it to
`FX_SetupSoundBlaster` (`SOUNDS.C SoundStartup`); Apogee's `BLASTER_Init` saves the masks and
hooks vector 08h + 7 = 0Fh; `BLASTER_EnableInterrupt` opens IR7; the card pulls IR5, which
stays masked; `MV_TestPlayback` sees no `MV_MixPage` change in two seconds with the DMA
moving (`if ( pos > 0 ) MV_SetErrorCode( MV_IrqFailure );`, "Playback failed, possibly due to
an invalid or conflicting IRQ."); `SoundStartup` then calls `Error( FX_ErrorString( FX_Error ))`
(`Error`'s body is not in the released sources; `GAME.C` does not define it) and the record
shows the game ending with exit code 1. This is what an SB16 at
IRQ 5 does with a game configured for 7. The VMM behaves as the 8259A and the card: **no
VMM defect**. The host replay below reproduces the owner's PIC state bit for bit
(`imr=ff78 irr=0020 isr=0000`).

The same stale value is in 10 of the 20 pinned trees (all measured on the IRQ 7 image):

| Title | File (installed pin) | Saved field | Format source |
| --- | --- | --- | --- |
| duke3d | `DUKE3D.CFG` | `BlasterInterrupt = 7` | Duke3D `source/CONFIG.C` 640-641 |
| shadowwarrior | `SW.CFG` | `BlasterInterrupt = 7` | SW `source/config.c` 590-591 |
| doom | `DEFAULT.CFG` | `snd_sbirq 7` | DMX defaults table (Heretic/Hexen below; same DOS DMX format) |
| heretic | `HERETIC.CFG` | `snd_sbirq 7` | Heretic `M_MISC.C` 483-485, `I_SOUND.C` 288-294 |
| hexen | `HEXEN.CFG` | `snd_sbirq 7` | Hexen `M_MISC.C` 553, `I_SOUND.C` 267/272 |
| rott | `SOUND.ROT` | `SBIrq 7` | ROTT `rott/RT_CFG.C` 291 |
| descent | `DESCENT.CFG` | `DigiIrq=7` | Descent `MAIN/CONFIG.C` 108/224-225, `MAIN/DIGI.C` 740-743 |
| descent2 | `DESCENT.CFG` | `DigiIrq=7` | same format |
| raptor | `SETUP.INI` | `[Music] Irq=7`, `[SoundFX] Irq=7` | the INI's own section/key names |
| terminal | `SOUNDRV.COM` | word at file offset 108h = 0007h | DIGPAK `DIGPKAPI.DOC` 190-206 |

Terminal Velocity's `SOUNDRV.COM` is its `SB16.COM` with one word changed (108h: FFFFh in
`SB16.COM`, 0007h in `SOUNDRV.COM`; base 0220h at 106h in both): DIGPAK's documented IRQ word,
which a setup program pokes. Wacky Wheels' `WACKY.CFG` is binary with no published layout
(a word 0007h sits next to 0220h at offset 38h); its SETUP never asks for the SB IRQ (its only
"Irq" fields are the COM-port settings) and `WW.EXE` contains Apogee's BLASTER-variable parser
messages, so it most likely takes the IRQ from `BLASTER` (now I5) at run time. It is not
rewritten (see Decisions). The other nine titles have no saved SB IRQ in their tree (they ask
`BLASTER` or detect).

## Primary sources

- Intel 8259A data sheet, order 231468-003
  ([PDF](https://pdos.csail.mit.edu/6.828/2010/readings/hardware/8259A.pdf)): p. 14 OCW1 "sets
  and clears the mask bits in the interrupt Mask Register (IMR) ... M = 1 indicates the
  channel is masked (inhibited), M = 0 indicates the channel is enabled"; p. 9-10 ICW1 starts
  initialization, item b "The Interrupt Mask Register is cleared"; p. 16 "Masking an IR
  channel does not affect the other channels operation".
- Creative Labs, Sound Blaster Series Hardware Programming Guide
  ([PDF](https://www.phatcode.net/res/243/files/sbhwpg.pdf)): mixer 80h selects IRQ 2/5/7/10
  (p. 2-6/2-7); IRQ 5 factory default (p. 5-6). Already cited by fx-sbirq5 and fx-dukeirq.
- DPMI 0.9 specification ([HTML](https://www.phatcode.net/res/262/files/dpmi09.html)) §2.4,
  §2.4.1: hardware interrupts go to the protected-mode handler first, "even for interrupts
  that occur in real mode"; exception handlers (0203h) are a separate table from interrupt
  handlers (0205h).
- Apogee Sound System as released with Rise of the Triad (GPL)
  [audiolib/SOURCE/BLASTER.C](https://github.com/videogamepreservation/rott/blob/master/audiolib/SOURCE/BLASTER.C):
  `BLASTER_EnableInterrupt` 269-280 (`mask = inp( 0x21 ) & ~( 1 << Irq ); outp( 0x21, mask );`),
  `BLASTER_Init` 2185-2187 (saves both masks), `BLASTER_DisableInterrupt` 306-308 (puts back only
  the BLASTER IRQ's saved bit), `BLASTER_Shutdown` 2316 (restores the vector), EOI 414-419;
  [MULTIVOC.C](https://github.com/videogamepreservation/rott/blob/master/audiolib/SOURCE/MULTIVOC.C)
  `MV_TestPlayback`. Duke Nukem 3D's copy of `BLASTER.C` is byte-identical.
- 3D Realms Duke Nukem 3D source release:
  [source/CONFIG.C](https://github.com/videogamepreservation/dukenukem3d/blob/master/source/CONFIG.C#L640-L641),
  [source/SOUNDS.C](https://github.com/videogamepreservation/dukenukem3d/blob/master/source/SOUNDS.C#L67-L70);
  `GAMEDEFS.H` 50 `#define SETUPFILENAME "DUKE3D.CFG"`.
- Shadow Warrior source release (3D Realms, 2005; mirror carrying its readme):
  [source/config.c](https://github.com/dos-games/vanilla-shadow_warrior/blob/master/source/config.c#L590-L591).
- Raven Heretic/Hexen source releases:
  [Heretic M_MISC.C](https://github.com/videogamepreservation/heretic/blob/master/M_MISC.C#L483-L485)
  (`{ "snd_sbirq", &snd_SBirq, -1 }`),
  [Heretic I_SOUND.C](https://github.com/videogamepreservation/heretic/blob/master/I_SOUND.C#L288-L294)
  (`SB_Detect(&snd_SBport, &snd_SBirq, &snd_SBdma, 0)` / `SB_SetCard(...)`); Hexen `M_MISC.C` 553.
  The DMX library source is not released.
- Rise of the Triad [rott/RT_CFG.C](https://github.com/videogamepreservation/rott/blob/master/rott/RT_CFG.C#L291)
  (`ReadUnsigned ("SBIrq", &SBSettings.Interrupt );` from `SOUND.ROT`).
- Descent source release (Parallax licence, non-commercial):
  [MAIN/CONFIG.C](https://github.com/videogamepreservation/descent/blob/master/MAIN/CONFIG.C#L224-L225)
  (`DigiIrq`, decimal), [MAIN/DIGI.C](https://github.com/videogamepreservation/descent/blob/master/MAIN/DIGI.C#L739-L743)
  (`sSOSHardwareSettings.wIRQ = digi_driver_irq`).
- DIGPAK, J. W. Ratcliff (MIT):
  [DIGPKAPI.DOC](https://github.com/jratcliff63367/digpak/blob/master/DIGPKAPI.DOC#L190-L206):
  "At byte locations 106h, 108h, and 10Ah ... Base Hardware Address: 106h offset in file.
  IRQ: 108h ... Your setup program can poke new values into these locations".
- Windows 98 Resource Kit (`build/rskt`), chapter 12: "Overview of Multimedia" (WDM drivers
  provide a virtual Sound Blaster Pro for MS-DOS-based games; no IRQ translation for a game's
  own configuration) and "Troubleshooting Multimedia": "Make sure the sound card settings do
  not conflict with other hardware ... Verify port and IRQ settings." The resolution of a
  game configured for another IRQ is the game's configuration, not the PIC.

## Audit: every place that treats IR5 specially

| Place | What it does | Verdict |
| --- | --- | --- |
| `src/kernel/vm/dosvm_pic.c dosvm_pic_register` | OCW1: `p->imr = value` verbatim; ICW1 resets the chip (IMR 0) | 8259A; no per-line rule |
| `src/kernel/vm/dosvm_bios.c pic_io`, `io_dispatch`, `dosvm_io_hot` | Ports 20h/21h/A0h/A1h from V86 and protected mode (same trap path, `dosvm.c` I/O emulation) go to `dosvm_pic_register`; ICW1 also cancels owed requests | correct |
| `src/kernel/vm/dosvm.c game_create` | VM reset state IMR F8h/FFh: IR5 masked until the guest opens it | correct (unchanged since F3) |
| `src/kernel/vm/dosvm.c dosvm_task_audio_irq` | Schedules the VM for the card's current line (`s->irq`), honouring that line's mask | generic |
| `src/kernel/vm/dpmi_dispatch.c dpmi_deliver`, `dpmi.c` 0203h/0205h | IRQ n -> vector base + n -> `d->vec[]` (interrupt table), never `d->exc[]`; IR5 = 0Dh reaches the 0205h handler, not the #GP exception handler | correct (host test `pm5`) |
| `src/kernel/vm/dosvm_sb16.c` (`sb_irq_bits`, mixer 80h, `dosvm_audio_reset`) and `dosvm_audio_state.h DOSVM_SB_IRQ 5` | The card's line; a reset withdraws only its own request (`dosvm_irq_line`) | never writes the IMR |
| `src/kernel/vm/dosvm_lpt.c capture_irq`, ECP Config B | LPT2 polled since fx-sbirq5: no IR5 request, Config B 00h | `tests/host/dos_print_test.c` (run via `test_lpt.py`) |
| `src/kernel/vm/dosvm_pit.c`, `dosvm_mpu_poll.inc`, `dosvm_kbd.c`, `dosvm_perf.inc` | Read the IMR (bit 0, diagnostics) | read-only |
| `src/kernel/vm/biosvm.c` | Firmware VM masks everything | not the DOS VM |
| `src/vm/hdpmi_session_adapter.asm cv_if_disable` | Masks device lines on a client's virtual CLI | 0.8 HDPMI adapter, not built for the F0 image (`docs/design/foundations-transition.md`: retire) |
| `src/kernel/drivers/lpt.c` | Physical LPT IRQ 5/7 rule | host hardware, not the VM |
| `scripts/dos_conformance.py AUTO`, `scripts/build_games_disk.py` | BLASTER I5; games-disk Duke/WAR2 files at 5 | correct (fx-sbirq5) |
| **`tests/dos-titles/games20.json` installed trees** | Measured on the IRQ 7 image: 10 titles saved IRQ 7 | **the defect** |

## The fix

`scripts/test/dos_games.py`: `factory_sb_irq(title_id, files)`, applied by `stage()` to the
private staged copy (before `svga_config`, so the Duke SVGA recipes get it too). For each title
in `SAVED_SB_IRQ` it changes only the saved IRQ field of the game's own SETUP output from 7 to
`DOSVM_SB_IRQ` (read from `src/kernel/vm/dosvm_audio_state.h`), the value that SETUP writes on
the current image; the measured pins and the cache stay untouched. It refuses (ValueError)
a missing or duplicated key, a key outside its INI section, any value other than 7 or 5, and a
DIGPAK driver that differs from its pristine copy outside the IRQ word; a tree that already
says 5 (re-measured) is left as it is, and a tree without the file is skipped. Every rewritten
file is in its install plan's `comparison.config` list, so `verify_copied` reports it as
rewritten configuration, never as a changed game file.

Checked read-only against the lead's pinned trees (pins verified by SHA-256 first): exactly one
byte changes per file (two in `SETUP.INI`), `7` (37h) -> `5` (35h), or 07h -> 05h at 108h:

| Title | File | Pinned SHA-256 | Staged SHA-256 |
| --- | --- | --- | --- |
| descent | DESCENT.CFG | `fe4b601afcb631c0f0fe599bf5b5fbbd998d29fc8ddcd0d36df497a444d50ea7` | `e498c5beed8bd09f9b0c992dac3b77bf1388f6f858884ed54ffa0b584523180f` |
| descent2 | DESCENT.CFG | `177dc8888e0c6485942dc07f0181b43453a86b617ebfaa94f959f2a68e30add1` | `3bebdc70fa580feb5ac41ebdee6bca2821a52ded5d7aee04c8692dbd04aabacf` |
| doom | DEFAULT.CFG | `c3b5186bbd9b05f5bf4882e2dcc54925a900f7cba9c65e22c7606de36de1e430` | `b3c47333baffe4b6fd6be97657a9da303611e4f7264119cb537c01f6d35b3c98` |
| duke3d | DUKE3D.CFG | `948787714f05994ef919b8a8ae04c77277197df9c659e0d2843a61a1b500c51a` | `b56542b35f156ac2b9c1ad1037e59bb37e5466fa0863765ac24ecd306d6ddc11` |
| heretic | HERETIC.CFG | `32f2e4959387f0966cad22ed7a841459259436c39685935c6d3ccd333d4d4c72` | `a5bdd211f3043bdf074c51a83578e87a4d98ddbee7986903c1321178b68a2a5c` |
| hexen | HEXEN.CFG | `2fa712c9efa26d4d047404c8159dd15fbbd3270d2d7830bcc231f605009d6c02` | `a044ad6c37df65bab7a4987b1b64d9d3cd66c2208b0eb956e824789fdac6e2c7` |
| raptor | SETUP.INI | `b8273f55a3b77a7488aa3942a56a1e6843eb0c36b723652dae63bdc15675ceb6` | `ba5b73a57bbf99cdb076bb981e9a84131783eced1e1292cb18ce2382c99bc88a` |
| rott | SOUND.ROT | `03297fafa605b5e498d2a320f52a254001babefdbef904e0e7ac483307cd79e1` | `4b57d36f4e5806b30efae5db6f7478cb16280120171bd1209ed6e023f4089631` |
| shadowwarrior | SW.CFG | `c4faa4e5776d5ad42e1e7482313d34bfd37fbd73ca189fb67fbd02da3bb9aab2` | `0434d48ab0e2cf106d95eb490dd215a3853c1e4b1dfe66f69a8051648b074f84` |
| terminal | SOUNDRV.COM | `5798320fc4c32135dec62962ee1d45364f3a4cef44d719f23d9603966a36708e` | `d36d5d2a1e86d7b76fb52ed6645cb191fab9bf5bdebd7741210c4acf90399ee9` |

The DOS VESA recipes' record (`docs/validation/fx-dosvesa.md`: "changing only ScreenMode,
ScreenWidth and ScreenHeight") now also gets this IRQ change in the same staged `DUKE3D.CFG`.

No product code changes: the VMM, the PIC, the DPMI host and the card already behave as the
8259A and an SB16 on IRQ 5.

## Host tests

- `tests/host/dosvm_irq5fix_test.inc` (`CIUKI_VM_IRQ5FIX`, part of the default `dosvm_test`
  run; focused: `scripts/test/host_kernel_tests.sh --dosvm-irq5fix`). The guest's PIC accesses
  are trapped protected-mode `IN AL,21h`/`OUT 21h,AL`; DSP reset/version/commands, mixer 82h,
  the 2xEh acknowledge and the EOI are guest instructions; vectors set as DOS/4GW does (0205h
  PM handler, 0303h callback + 0201h real-mode passup) beside DOS/4GW-style 0203h exception
  handlers for 0Dh and 0Fh. 16- and 32-bit clients:
  - `pm5`: Apogee init and `MV_TestPlayback` with `BlasterInterrupt` 5 on the factory card:
    IMR F8h -> D8h by the guest's own write, 8 services on vector 0Dh through 0205h, no #GP
    handler entry, no passup, the IMR never moves otherwise; shutdown restores F8h.
  - `rm5`: the same while the test loop polls the DOS clock (INT 21h AH=2Ch reflected to real
    mode, DOS's STI): all 8 services interrupt real-mode DOS and run in the PM handler
    (DPMI 0.9 §2.4.1).
  - `pm7`: card (mixer 80h) and title both on 7: 8 services on vector 0Fh, exception 0Fh
    handler untouched.
  - `trial`: the owner's state: card on 5, title on 7. IMR F8h -> 78h, `irr=0020 isr=0000`
    (the upd12y record), DMA moving, merged blocks, no service in two seconds: `MV_IrqFailure`.
  - `mask`: DSP reset/commands, mixer reset and 80h/81h, virtual CLI/STI, DPMI 0400h/0900h-0902h,
    INT 21h reflection, timer and SB interrupts never move IMR bit 5, open or closed; a masked
    request waits in IRR5 and the guest's own unmask delivers it; ICW1 clears the IMR.
  - `sources`: mixer 80h and the mixer/DSP resets move only the card's line.
- Mutant check (bounded, restored): `p->imr = value | 0x20` in `dosvm_pic_register` makes
  `pm5` fail at the IMR check.
- `tests/host/test_irq5fix.py` (in `host_kernel_tests.sh` after `test_sbirq5.py`): synthetic
  files in each format change only the IRQ field; idempotent at 5; refusals; files absent from a
  tree are skipped; every rewritten path is pinned and listed as plan configuration; `stage()`
  applies it before `svga_config`.

## Decisions for the lead

1. **Fixture source.** Keep the stage-time rewrite (what fx-sbirq5's "What users must do"
   item 3 tells users: edit the saved IRQ to 5), or re-measure the 10 installed trees on an
   IRQ 5 image (installer plans already type `SET BLASTER=A220 I5 ...`) and re-pin
   `games20.json`; the rewrite then becomes a no-op and can be removed.
2. **Wacky Wheels.** Not rewritten (binary `WACKY.CFG`, no format source; the game most likely
   reads `BLASTER`). If `acc-dos-wacky` loses its digital effects, re-measure its tree.
3. **Calibration screens.** Several SETUP observations in the calibration plans still say
   "IRQ 7" (doom, heretic, hexen, rott, duke3d, shadowwarrior, descent, descent2, terminal);
   they will show 5 on the new image (fx-sbirq5 already lists this).

## QEMU cases for the lead

On the image with this change (the fix is in the test harness; the image itself is the
upd12y candidate's), one QEMU at a time:

```
scripts/test/acceptance.sh --case acc-dos-duke3d
scripts/test/acceptance.sh --case acc-dos-doom --case acc-dos-quake --case acc-dos-wolf3d \
  --case acc-dos-rott --case acc-dos-keen4 --case acc-dos-heretic --case acc-dos-hexen \
  --case acc-dos-descent --case acc-dos-descent2 --case acc-dos-shadowwarrior \
  --case acc-dos-wacky --case acc-dos-cosmo --case acc-dos-duke2 --case acc-dos-raptor \
  --case acc-dos-hocus --case acc-dos-biomenace --case acc-dos-blakestone \
  --case acc-dos-terminal --case acc-dos-jazz --case acc-dos-games
scripts/test/acceptance.sh --case acc-ipx-doom --case acc-ipx-rott --case acc-ipx-duke3d \
  --case acc-ipx-heretic --case acc-ipx-hexen --case acc-ipx-descent --case acc-ipx-descent2 \
  --case acc-ipx-shadowwarrior --case acc-ipx-terminal --case acc-ipx-quake
```

and the three `tests/suites/dos-vesa.json` Duke SVGA recipes. Expected in each staged run:
`[vm-audio] ... irq=5`; no `[dosvm] irq_wait ... irq=5 ... imr=ff78` (IMR bit 5 clear while the
game plays); non-zero `[dos-output] ... path=pcm ... energy`; no `[dpmi] exit ... ax=4c01`
before graphics; the fixture record's staged file hashes as in the table above. Duke Nukem 3D's
own SETUP sound test (fx-dukeirq/fx-sbirq5 sequence) with IRQ 5 plays the sample.
