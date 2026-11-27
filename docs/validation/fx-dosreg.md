# fx-dosreg: three DOS game acceptance failures on image 5cfff0de

Directive: `docs/directives/fx-dosreg.md`. Written 2026-11-26 (clock read
15:48 CET). Host analysis of the supplied evidence only: no QEMU, no image
build. The evidence is in `build/codex/evidence-dosreg/` (runs `ba3e9d77`
Duke Nukem II, `b76dcfb3` Hocus Pocus, `197f5275` Blake Stone, image
`5cfff0deaaf6e494`, build `2357bc180`). Full commands and exit codes are in
`build/codex/dosreg-report.md`.

## Verdict

The serial logs show no change in the DOS VM path between `c4ceefb9b` and
`2357bc180` that explains the three failures. In each run a host-timed
stimulus of the recipe met the game at a moment the recipe has no margin for:

| Case | What the log proves | Why the step failed |
| --- | --- | --- |
| acc-dos-duke2 | The first skip key reached the 8042 21 ms before the intro movie ended by itself (serial 1687-1692). `STORY.MNI` opens next (1710), and every later key is followed by `ACTORS.MNI` / `STORY.MNI` lookups. | A key during the movie leads to the main menu; after the movie the game shows the paged Story, so the six keys turned Story pages. The checkpoint frame is a Story page. |
| acc-dos-hocus | The confirming `Y` of the quit was read by the game after the runner had released it: `why=queued us=109` (serial 2306). The retry `Q` was held 4.4 ms (2388). | The game's own handler keeps a key table; a make and break delivered together are never sampled. The quit confirmation was not answered and the run ended in the level. |
| acc-dos-blakestone | The first `Esc` opened the control panel (`SAVEGAM?.BS1` lookup, serial 2620). The second left the host 5.02 s later, about 2.5 kernel seconds (near kernel 174.8 s). The panel's first sound session starts at kernel 174.6 s or later (2635-2638); the menu is drawn and faded in after that. | The panel was not yet reading keys. The Wolfenstein 3-D menu loop polls the key state, so a key pressed and released before it starts is lost; `Y` did nothing and the two `Enter` chose NEW MISSION and a mission. Final frame: "Start a NEW game? (Y/N)". |

Limit of this verdict: no serial log of these three cases on image e1452a33
survives (the passing run's directories are gone). The comparison base is
image d23a3dd3 (2026-11-16, the earlier AC'97 transport) for Hocus Pocus and
Blake Stone, and one e1452a33 boot log for the host/guest rate. The QEMU runs
that would close this are listed at the end.

## Sources and decisions

- QEMU invocation manual, `-icount`
  (https://www.qemu.org/docs/master/system/invocation.html): "The virtual cpu
  will execute one instruction every 2^N ns of virtual time"; with the default
  `sleep=on` a sleeping CPU's virtual time advances at normal speed. The
  qemu-t23 profile uses `-icount shift=1,sleep=on`: a busy guest gets as much
  kernel time per host second as TCG can execute (0.34 to 0.58 measured), an
  idle guest gets 1. The runner sleeps and holds keys in host time
  (`scripts/test/acceptance.py` `_perform`: `time.sleep(item['hold'])`;
  `dos_games.input_actions`: "Holds are host time, not a guarantee of an
  application sample"). Decision: keep the kernel as it is; a recipe that
  depends on a fixed number of host seconds is the defect.
- Duke2Reconstructed, `SRC/MAIN.C`
  (https://raw.githubusercontent.com/lethal-guitar/Duke2Reconstructed/main/SRC/MAIN.C):
  `RunMainLoop` calls `ShowApogeeLogo`, then `ShowAttractLoop`, then the
  `Main_Menu` script. `ShowAttractLoop`: `if (ShowIntroVideo()) { return; }`
  (a key during the movie goes to the menu and sets
  `skipStoryInAttractLoop`); otherwise, on the first pass,
  `ShowScriptedUI("&Story", "TEXT.MNI")`. `SRC/SCRIPT2.C` `InterpretScript`:
  `//WAIT` calls `AwaitInput()` for each page. `SRC/MUSIC.C`: the timer
  interrupt runs 280 times per second. The log's 274.5 timer interrupts per
  kernel second agree. Decision: the first key must land inside the movie;
  move it to the middle of the measured window.
- id Software, Wolfenstein 3-D source (Blake Stone uses this menu engine),
  https://raw.githubusercontent.com/id-Software/wolf3d/master/WOLFSRC/WL_MENU.C,
  `WL_PLAY.C` and `ID_IN.C`: `CheckKeys` takes `LastScan`; for Escape it runs
  `StopMusic`, `ClearMemory`, `VW_FadeOut`, then `US_ControlPanel(scan)`.
  `US_ControlPanel` draws the menu, `MenuFadeIn`, then loops on `HandleMenu`;
  its `case -1: case quit: CP_Quit();`. `CP_CheckQuick` `case sc_F10` asks
  `Confirm(...)` and quits without opening the menu. `INL_KeyService` sets
  `Keyboard[k]` and `LastScan` on a make and clears `Keyboard[k]` on a break;
  `IN_ClearKeysDown` zeroes the table. The bstone port's `3d_menu.cpp`
  (https://raw.githubusercontent.com/bibendovsky/bstone/master/src/bstone/src/3d_menu.cpp)
  orders `SetupControlPanel(); StartCPMusic(MENUSONG);` as the Blake Stone log
  does (savegame lookup, then the music session). Not verified from the
  fetched text: the body of `HandleMenu` (the fetch was truncated; the
  Escape test on `Keyboard[sc_Escape]` is from the same file's
  `MouseSensitivity`). Decision: the F10 route of the fx-accdos53L candidate
  is the right one; it crosses no fade.
- `src/kernel/vm/dosvm_kbd.c` (IBM PS/2 Technical Reference, keyboard
  controller; `docs/validation/fx-dukekeys.md`): a break follows its make at
  the next IRQ 1 completion; exposure is observed, never stretched. An 8042
  does the same when the CPU leaves the make unread. Decision: retained.
- Windows 98 Resource Kit, local `build/rskt/wrkc28_3.htm` (virtual devices
  keep each VM's device state), `wrkc28_4.htm` (Virtual Machine Manager,
  process scheduling) and `wrkc27_3.htm` (MS-DOS program properties, idle
  sensitivity): nothing there gives a VM a minimum key exposure. Decision: no
  keyboard policy change.
- `src/kernel/vm/dosvm_opl_poll.inc` (fx-oplpoll): an OPL status-read delay
  is retired in one exit for the loop forms it decodes. Hocus Pocus's sound
  driver is not among them (below).

## Evidence

### Duke Nukem II, run ba3e9d77

Kernel milliseconds from the serial log:

| Event | Serial line | Kernel ms |
| --- | --- | --- |
| Full screen granted (`fullscreen_watch`) | 1260 | 75742 |
| Apogee logo, first frame | 1304 | 78393 |
| Intro movie, first frame (after the `RANGEA.IMF` lookup, 1378) | 1398 | 84877 |
| Movie's digitized sample (`play_dma=1 hz=7042`) | 1462 | about 90930 |
| Mode 0Dh that ends the movie (`fullscreen_exec fn=000d`, `fullscreen_mode mode=13`) | 1684-1688 | |
| First skip key waiting in the 8042 (`pending=1 obf=1 wait_ms=21`) | 1689 | |
| First frame after the movie | 1692 | 112166 |
| `STORY.MNI` lookup | 1710 | |
| Key exposure record of that first key: `code=02d why=live us=16558` | 1718 | |

The runner sent the key 65.04 host seconds after the full-screen record
(`result.json`: 151.26 and 216.303). In that time the guest advanced 36.4
kernel seconds: rate 0.560. The movie runs from 9.1 to 36.4 kernel seconds
after full screen, so the reviewed 60 s wait (plus the 5 s settle) put the
key on the movie's last frame. Three percent slower the key lands 1.1 s
before the end. The boot phase of the same run (`b1-display`) ran at 0.542
kernel seconds per host second, against 0.527 in the one e1452a33 log that
survives (`acc-installers/ac72ddd6`): a host difference of that size is enough.

History: on image 02395c2c (2026-11-01, `fx-duke2ready.md`) the same key
arrived 19 kernel seconds into the movie; the guest then advanced about 0.34
kernel seconds per host second. The recipe was not changed while the guest
got faster.

### Hocus Pocus, run b76dcfb3

- Key exposure records of the quit phase (serial 2242-2437): `Esc` 68.5 ms,
  `Q` 68.6 ms, `Enter` 70.4 ms, `Y` `why=queued us=109`, `Q` 4.4 ms, `Enter`
  59.3 ms with 2.75 M foreground cycles, `Y` 72.7 ms.
- `[vm-audio] cadence`: every 5 s window has 17 to 19 interrupt deliveries
  later than 20 ms; `ack_max_ms` reaches 206 (serial 3795). Image d23a3dd3
  shows the same pattern (16 per window, maximum 151 ms): this is the game.
- `perf_port`: 1,808,856 trapped accesses of port 220h and 1,810,494 of 222h
  in the run's logged perf windows, 9.0 and 8.4 us each (d23a3dd3: 8.9 and
  8.3 us). The game's sound driver writes the OPL with a status-read delay
  loop that `dosvm_opl_poll.inc` does not retire (Duke Nukem II: 10,277 exits
  of 388h in the windows of its whole run). The records sampled during those
  exits show IRQ 0 in service (`isr=01`) with IRQ 1 requested (`irr=02`,
  serial 2219): the keyboard waits behind that handler.
- A 0.2 s host hold lasts 94 to 116 kernel ms at the measured rates
  (0.47-0.58), less than the 206 ms stall: the make can be read after the
  release. The final frame is still the level. The lightning bolt in it
  follows the `Alt` of the runner's SysRq dump (`send-key alt, print, t` just
  before the two failure screendumps in `qmp.log`; serial 4097-4098).

### Blake Stone, run 197f5275

- `Esc` 1 sent at host 364.551, record `code=001 why=live us=54457` (serial
  2619), then the `SAVEGAM?.BS1` lookup (2620, kernel 172.6-174.1 s).
- The control panel's sound session starts after kernel 174.6 s (2637-2638:
  `transport source-stop published=577`, `start`).
- `Esc` 2 sent at host 369.570: 5.02 host seconds, 2.47 kernel seconds at the
  phase's rate 0.493. Its record (`us=64032`, serial 2648) shows the guest's
  handler read it; the menu did not act on it.
- `Y` (2682) and the two `Enter` (2811, 2971) follow. Final frame: the
  mission list under "Continuing past this point will end the game you're
  currently playing. Start a NEW game? (Y/N)".
- Fades poll port 3DAh; each read costs about 0.70 ms of guest time on both
  images (0.72 ms on d23a3dd3), so a 30-step fade-out, the loads and a
  fade-in take more than two kernel seconds.

## The DOS VM between c4ceefb9b and 2357bc180

`git diff c4ceefb9b 2357bc180 -- src/kernel/vm apps/dosbox` and the audio,
input and core files the VM calls:

| Change | What it touches on this path | Finding |
| --- | --- | --- |
| fx-accreg `0cc1c2307` | `dosvm_shell_idle` also needs the last idle wait to be INT 28h or INT 16h | Affects only the shell-ready and forced-close tests. The three games never exited (final frames); fourteen other DOS cases returned on this image. |
| fx-bootmap2 `41d7d04e3` | Static buffers of `vm_source.c`, `dosvm_cdaudio.c`, `dosvm_programs.c`, `lease_input.c`, `midi_service.c`, serial and console moved to `kpages_alloc` | One pointer indirection. Per-exit costs unchanged (table below). |
| fx-audioroute `b886ae7f9`, fx-irqstall `f4bbc2f29` | The ICH AC'97 moved from `ac97.c` to `drivers/audioroute/native.c` (Linux intel8x0) | The refill worker's share is 6-10 % (Blake Stone) against 12-13 % on d23a3dd3; a transport stop sleeps 1 ms in the worker. The VM thread only calls `audio_wake`. No stall of the VM in the logs. |
| fx-kmod K1 `8fc880a0b` | Module band, `ktimer`/`kwork` additions, four more kernel page tables (`large_ro=0`) | No exit path changed; costs unchanged under instruction counting. |
| fx-mouseaccel `9b8ce3a38` | Pointer acceleration in `pointer_track` and the input lease | `dosvm_mouse.c` is unchanged; the DOS VM receives raw motion. |
| DRM / gpuplat / xddx | `core/display.c`, `drivers/fbdev.c` | Full-screen VGA exits cost the same (3DAh 0.70 ms, DAC 15 us). |
| Runner `e4d3aca95`, `6526ed733` | Serial budget, private payloads, installer evidence | No stimulus timing change. The three recipes are byte-identical in both builds. |

Measured on d23a3dd3 (2026-11-16) and 5cfff0de, same recipes:

| Figure | d23a3dd3 | 5cfff0de |
| --- | --- | --- |
| Blake Stone exit cost: `io` / `rm_int` / `timer` / `vga_io` (us) | 25.2 / 53.3 / 84.4 / 699 | 28.5 / 54.2 / 86.4 / 684 |
| Hocus Pocus exit cost: `io` / `rm_int` / `vga_io` (us) | 8.5 / 247 / 162 | 8.8 / 237 / 133 |
| Blake Stone, enter-game: kernel s per host s; timer IRQs per host s (logged perf windows) | 0.449; 298.7 | 0.458; 286.0 |
| Hocus Pocus, enter-game: kernel s per host s; timer IRQs per host s (logged perf windows) | 0.439; 142.3 | 0.470; 154.5 |
| Blake Stone `[cpu] top`: dosvm / audio-refill | 73.8-74.7 % / 12.0-12.6 % | 75.5-79.0 % / 5.9-9.7 % |
| Hocus Pocus late interrupt deliveries (>20 ms per 5 s), longest | 16; 151 ms | 17-19; 206 ms |

Game progress per host second differs by -4 % (Blake Stone) and +9 % (Hocus
Pocus) between the two images. The three recipes have less margin than that.

## Changes

- `tests/dos-titles/gameplay/duke2.json`: the wait before the first skip key
  is 30 s (was 60 s); `verified` false with a note. With the 5 s settle the
  key lands 19.6 kernel seconds after full screen at rate 0.56, inside the
  movie with at least 2 s on each side for every rate from 0.32 to 0.98. The
  keys, their spacing, the play phase and the quit are the reviewed ones.
- `tests/dos-titles/gameplay/hocus.json` (already an fx-accdos53L candidate):
  the seven quit keys are held 0.7 s. At the lowest measured rate (0.44) that
  is 308 kernel ms: after the longest measured stall the make is still down
  for 102 ms, more than an undisturbed standard hold gives (88 ms). At the
  highest rate it is 406 ms, below the 500 ms typematic delay.
- `tests/dos-titles/gameplay/blakestone.json`: unchanged. The fx-accdos53L
  candidate (F10, `Y`, `Enter`, `Enter`) already avoids the menu fade.
- `scripts/test/dos_keys.py`, called from `acceptance.py` for DOS game cases:
  `acceptance.dos_keys` in `result.json` lists every key whose make the game
  held for under 20 ms or read after the release, with its serial line and
  input step. It changes no verdict. On the three runs it names Duke Nukem
  II's first key (16.6 ms), Hocus Pocus's `Y` and `Q`, and one Blake Stone
  `Enter` of the entry phase (15.3 ms).
- Host tests: `tests/host/test_dosreg.py` (key records, the Duke Nukem II
  movie window, the Hocus Pocus hold, the Blake Stone route);
  `test_acc23_inputs.py` and `test_dos_calibrate.py` pin Duke Nukem II's new
  candidate state.

The promoted catalogue (`tests/dos-titles/games20.json`) and
`tests/suites/acc-t23.json` are not changed: promotion needs the lead's
exploration and review.

## QEMU runs for the lead

1. Explore and promote the three candidates, then regenerate the cases:
   `python3 -B scripts/test/dos_calibrate.py explore --gameplay --title duke2 --replace`
   (then `review`, `promote --gameplay --title duke2 --reviewer Lead`), the
   same for `hocus` and `blakestone`, and
   `python3 -B scripts/test/dos_games.py write-cases`.
2. Optional, to measure how often the promoted recipes fail on one image:
   `scripts/test/acceptance.sh --case acc-dos-duke2 --case acc-dos-hocus --case acc-dos-blakestone --keep`
   twice on 5cfff0de. Markers to read: for Duke Nukem II, whether
   `ifs-fail ... name=STORY.MNI` precedes the first
   `[dosvm] key ... code=02d` record; for the others, `[dosvm] key` records
   with `why=queued` or `us` under 20000 in the quit step.
3. Optional, to settle whether the guest got faster with fx-audioroute: one
   `--case acc-dos-duke2 --keep` on an image built from `c4ceefb9b`, reading
   the kernel ms of `fullscreen_watch`, of the `fullscreen_first_frame` after
   the second `fullscreen_exec fn=000d`, the first `[dosvm] key` record and
   the `[cpu] top=` lines.

## Open

- Host-timed waits remain in every promoted game recipe. Guest-clock waits
  and holds in the runner (`guest_time.GuestTime` already converts budgets)
  would remove the host-speed dependence, but every title would need a new
  calibration; not done here.
- Hocus Pocus leaves interrupts unserved for up to 206 ms because its OPL
  delay loop is not retired by `dosvm_opl_poll.inc`. The loop's instruction
  bytes are not in the evidence. A one-shot record of the code bytes at the
  first refused poll run of a VM generation would show which form to admit.
- `scripts/native_layout_inventory.py --check-classes` reports 17 unclassified
  hits at this head, all in `src/kernel/drivers/sata_controller.*`,
  `sata_native.c` and `netlinux/epic100.c` (other lanes); none in the files of
  this lane.
