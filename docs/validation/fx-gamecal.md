# fx-gamecal: the 14 gameplay cases acc-t23 reports NOT_RUN

- **Directive:** `docs/directives/fx-gamecal.md` (2026-11-03).
- **Image:** beta-img16, `/home/peronslayer/Desktop/CiukiOS-wt-beta-img16/build/f0/ciukios.img`, used read-only through the runner's qcow2 overlays.
- **Tool:** `scripts/test/dos_calibrate.py explore --gameplay` (profile `qemu-t23`, the runner's capped scopes). At most two calibration QEMU ran at a time while the beta-img16 acceptance was running, and only one after the lead's 22:46 instruction.
- **Runs:** `build/test-runs/dos-calibration/<run>` in the fx-gamecal worktree. The runner keeps only the five newest runs, so the serial lines of pruned runs that matter are quoted below.

## Tool change: one screen per input

**Problem.** A gameplay exploration kept only the checkpoint and the failure screen. So a route that went wrong left no record of the screen where it went wrong. For example, Raptor's run `1d37f907` had ended back in the hangar, and Descent II's run `556883af` on a black screen. The per-key screens of earlier rounds (for example wacky `e5e2d37e` in the dos-cal worktree) came from diagnosis cases with screendump actions added, not from the tool.

**Change.** `dos_gameplay.Session._perform` now writes a PNG of the screen before each key and each timed wait of the input phases (`start-game`, `enter-game`, `begin-game`, `play`, `quit`).
- The file name is `input-<step>-<phase>-<nn>-<input>.png`.
- Each PNG shows the screen as that input meets it. The next item's PNG therefore shows what the previous key did, after its pause.
- The files join the session's kept screens, so `run.py` keeps them on a passing run as well. The QMP `screendump` uses the PNG format, about 30-60 KB per screen.

**What stays the same:**
- The recipe, its pacing, `steps_identity`, promotion and the acceptance cases do not change.
- The acceptance `Session` never dumps.
- The only added time per input is one QMP screendump.

**Host test.** `GameplayTests.test_exploration_dumps_a_png_before_every_key_and_wait_of_the_input_phases` checks two things: one PNG per key and per wait of `enter`/`play`/`quit`, in order and with the input name; and an unchanged recipe with no `screendump`. Without the change the test fails, because no `input-*.png` exists.

## Single-player titles

| Title | Runs (beta-img16, `efc55365…`) | Result | Blocking defect |
| --- | --- | --- | --- |
| raptor | `1d37f907`, `4a1bc4bd`, `ad49943b` (quit route), `bd33c31f` (complete), `c2ad301f` (complete, recorded) | **promoted**, reviewer Lead | none |
| wacky | `9cbc18c0`, `fe37106c` (route), `d42b7f60` (QEMU SIGSEGV, host), `b11511d7` (complete), `2498ee3c` (Esc ignored in the race), `421d7668` (complete, recorded) | **promoted**, reviewer Lead | intermittent: the in-race Esc was ignored once in three race runs (below) |
| descent2 | `556883af`, `569305d5` | not promoted | **D1**: the game hangs in its exit, polling the MPU-401 status |
| jazz | `592fde80` (start failure), `37e304d7`, `0776ef6f` (quit route), `cdd418e3` (start failure), `9465dd83` (complete, recorded) | **promoted**, reviewer Lead | **D2**: Borland Pascal CRT `Delay` calibration divide overflow (Runtime error 200) at start, intermittent under TCG |

### Raptor (promoted, run `c2ad301f`)

**Enter** (unchanged from the earlier draft):
1. the Apogee and Cygnus logos and the intro, then the main menu;
2. New Mission; Name and Callsign `ACE`;
3. Choose Difficulty (`right, left, ret`);
4. the hangar: `right` to Fly Mission, `ret`;
5. NAVCOM: `down, ret`;
6. a 40 s load, then flight.

**Play:** `up, ctrl`. Between the gameplay checkpoint and the quit the score rises from $00011050 to $00011750.

**Quit:**
1. `esc` opens "Abort Mission?" with YES under the cursor; `ret` aborts.
   - The earlier `left` moved the cursor to NO: in run `1d37f907` the game resumed.
2. In the hangar, after a 25 s wait, one `up` moves from SUPPLY ROOM to EXIT HANGAR; `ret`.
   - In `4a1bc4bd` the two earlier `up` presses ended on SAVE PILOT.
   - In `1d37f907` one of the two was lost during the transition.
3. In the main menu the cursor starts on NEW MISSION. `up, up` wraps through RETURN TO GAME to QUIT; `ret`.
4. "EXIT TO DOS" YES: `ret`.
5. The order screen: `ret`, which returns to DOS.

**Evidence (`c2ad301f`):**
- every step passes;
- fullscreen mode 13h;
- `play_dma=1 hz=11025`;
- `opl_writes=350`;
- `program returned … early=0`;
- `cleanup result=0 data_loss=0`;
- the tree has 8 files, unchanged and sealed.

**Region `[608,0,32,400]`:** the right border with the shield gauge, which exists only in flight.
- Hash `bd548f01…`, identical in all four flights: `1d37f907`, `4a1bc4bd`, `bd33c31f` and `c2ad301f`.
- The playfield and the score are left out: they scroll, and enemies cross the score.

### Wacky Wheels (promoted, run `421d7668`)

**Enter:**
1. the title, the intro, Beavis Soft, Esc, the title, then the main menu;
2. Single Player Racing; Choose Vehicle (TIGI); Amateur Class; Lee & Jackson, Fast 12 HP;
3. Bronze Wheels Race, "Loading race 1";
4. the Bronze Wheels track preview, `ret`, then the race.

The earlier draft stopped at the race list; two more `ret` reach the race. Run `9cbc18c0` showed a lap-count menu (6/8/10 laps) between the class and the engine; `fe37106c`, `b11511d7`, `2498ee3c` and `421d7668` did not. In those runs Amateur leads directly to the engine choice.

**Play:** `up, ctrl`.

**Quit:**
1. `esc` opens the race menu (Back to Race, Leave Race, Save and Quit, Restart Race); `down`, then `ret` on Leave Race, which goes to the race list.
2. `esc, y` reach the main menu.
3. Eight `down` presses reach Leave Game; `ret`.
4. "Order Today" appears after a 20 s wait; `esc`. The text order screen follows; `esc` returns to DOS.

**Evidence (`421d7668`):**
- every step passes;
- fullscreen 13h;
- `play_dma=1 hz=11000`;
- `opl_writes=203`;
- `returned early=0`;
- `cleanup data_loss=0`;
- the tree has 8 files and is sealed: `WACKY.CFG` is rewritten (config), and `WACKY.DTT`, `WACKY1.HI` and `WACKY1.TIM` are added (runtime and high-score files).

**Region `[32,8,384,88]`:** the position digit, the item count and the duck count. The minimap and the race clock are left out. Hash `a0eb371a…`, identical in `b11511d7` (computed on its kept checkpoint) and `421d7668`.

**Open item, for the lead's judgment: the in-race Esc.**
- In `2498ee3c` the first `esc`, at race time 00:11.3, was ignored. The kbd record shows its make and break delivered and read (`[dosvm] kbd … in60=2 … data=81 … paced=1`), but no menu opened. The route then fell out of step.
- In `b11511d7` and `421d7668` the same `esc` opened the menu.
- The same run's race clock advances about 0.3 s per host second: 01.2 at play start, 11.3 thirty seconds later. The game therefore runs at about one third of real time under TCG, with three guests on the host.
- This matches the known class of a key-state table polled once per frame, where a make and break inside one frame are lost (fx-keyhold).
- The promoted route can fail the same way in acceptance. A guest-time hold check for this title belongs to the lead's input work, not to the step file.

### Descent II (not promoted): D1, a hang in the exit at the MPU-401

Both runs reach gameplay with every audio check passing:
- digital `play_dma=1 hz=11025 units=4096`;
- `opl_writes=369`;
- `midi_bytes=441 note_ons=3`: the General MIDI record is now present, so fx-mpurec/fx-mpuack hold.

**The quit route is mapped and correct.**
1. `esc` gives "Abort game?" YES; `ret`.
2. In the main menu, `up` to QUIT; `ret`.
3. The order screen; `ret`.

After the last `ret`, the game blanks the screen and never returns. The record is the same in `556883af` and `569305d5`:

```
[dosvm] kbd vm=1 gen=8146 ... data=9c handler=0 irr=80 isr=00 imr=fd vif=1 pm=1 ...
[dosvm] perf_port vm=1 port=0331 exits=34832 us=1180039
[dosvm] irq_wait vm=1 gen=8146 n=34 ms=4522 irq=7 cause=1 vif=1 pm=1 depth=0 pc=0267:000001ff ax=00bf irr=0080 isr=0000 imr=fffd owed=0000
[dosvm] irq_wait vm=1 gen=8146 n=36 ms=14521 irq=7 cause=1 vif=1 pm=1 depth=0 pc=0267:00000212 ax=003f irr=0080 isr=0000 imr=fffd owed=0000
... (n=43, ms=49521, the same pc and ax, until the 120 s timeout)
```

**What the record shows.** After the shutdown the game masks every IRQ but IRQ1 (`imr=fffd`). It then spins at `0267:0212` reading only the MPU status port 0331h, about 7,000 times a second, with no 0330h read. `ax=003f` is our status value with the acknowledge pending (bit 7 clear, "data available"). Before that, at `0267:01ff`, it read `00bf`.

**Likely cause** (a hypothesis for the fix directive; the guest code was not dumped):
- `mpu_byte()` (`src/kernel/vm/dosvm_sb16.c:604`) queues an FEh acknowledge for every FFh reset, in UART mode too.
- DOSBox's `MPU401_WriteCommand` resets without an acknowledge in UART mode ("do not send ack in UART mode"), so its status reads `0xbf`.
- A driver that resets the UART-mode MPU at exit and waits for "no data" (bit 7 set) without reading 0330h spins forever on our `0x3f`. This is consistent with HMI's SOS driver writing FFh after notes.

**Missing evidence.** The VM does not log `mpu_uart` or the reset at exit. The `mpu` diagnostic record is printed only when no note was played. The fix directive should add that record.

**Kept unpromoted.** The step file keeps the mapped route and the region `[392,300,128,86]`, the secondary-weapon panel (CONCSN MISSILE 004/006). It stays `verified: false`.

### Jazz Jackrabbit (promoted, run `9465dd83`); D2, Runtime error 200 at start

**Enter** (unchanged from the earlier draft):
1. GAMEPLAY OPTIONS: `up` to DONE, `ret`;
2. `esc` skips the intro;
3. New Game, Medium, episode 1 Turtle Terror;
4. "Loading Diamondus level one" (`w90`), then the level.

**Play:** `up, ctrl`.

**Quit:**
1. `esc` opens "ESC PRESSED"; seven `down` presses reach QUIT GAME; `ret` goes to the main menu.
2. Five `down` presses reach EXIT GAME; `ret`.
3. The credits ("The creators of Jazz thank you for playing") stay up until a key; `esc` returns to DOS.
   - In `0776ef6f` a `y` sent while the credits were fading in was not taken.

**Evidence (`9465dd83`):**
- every step passes;
- fullscreen 13h;
- digital `play_dma=1 hz=10050 units=2048` (Jazz's audio and music are digital);
- `returned early=0`;
- `cleanup result=0 data_loss=0`;
- the tree has 79 files, unchanged and sealed, plus `CONFIG.000`, which Jazz writes.

**Region `[0,362,400,36]`:** the health bar, the lives (03) and the world (01-1). The level timer and the animated weapon panel are left out. Hash `5b09adb5…`, identical in `37e304d7` and `9465dd83`.

**Promoted despite D2.** The calibration itself is correct, and an `acc-dos-jazz` failure will be a real "Jazz does not start". The lead decides whether the case blocks before D2 is handled.


**Run `592fde80`.** `JAZZ.EXE` returned before graphics:

```
[dpmi] exception vm=1 client=1 n=0b ... (nine segment-not-present loads by Borland RTM)
[dpmi] exception vm=1 client=1 n=00 error=00000000 cs=0227 eip=00003a2a ss=025f esp=00001ff8 depth=0 irq=-1 isr=0000 handler=0247:0000016d default=0 code=f7f1a31ce9b8 suppressed=4
[dpmi] exit vm=1 client=1 mode=pm int=21 ax=4c00 code=00 exceptions=13 ...
[console] dosbox: program returned vm=1 generation=8235 early=0
```

The faulting code in the serial record (`code=f7f1a31ce9b8`) is `div cx; mov [e91c],ax`. A local scan of the pinned `JAZZ.EXE` (file offset 0x33923; the bytes are not copied here) finds the complete instruction sequence around it:
- `mov ax,-28; cwd; call DelayLoop`;
- `not ax; not dx`;
- `mov cx,55; div cx`;
- `mov [DelayCnt],ax`.

This is the Borland Pascal 7 CRT unit's `Delay` calibration. It counts loop iterations for one 55 ms BIOS tick and divides by 55. When the quotient exceeds FFFFh, `DIV` raises #DE (Runtime error 200).
- The CPU threshold is about 200 MHz (Merlyn, CelesTrak, PEG wiki).
- VOGONS reports Jazz failing on Pentium II-class CPUs.

**Frequency.** The earlier record (fx-games20-calibration, `17d4edfd`, `a99e03ba`, `78cd2fa9`) had three failures in seven runs, with the same "returns before any key". On this image: two in five (`592fde80`, `cdd418e3`), with the identical record (`n=00` at `0227:3a2a`, `code=f7f1a31ce9b8`).

**Classification.** This is a defect of the game on fast CPUs, not of the VMM.
- Under TCG the emulated loop speed is near the threshold, so the failure is intermittent.
- On a real 1 GHz Pentium III it is expected on every start, in a Windows 98 DOS box too.

**For the lead.** Running Jazz (and any other BP7 CRT program) needs a compatibility measure. The published fixes either patch the executable (TPPATCH, ctbppat) or handle the overflow. A VMM-side equivalent would be an INT 0 handler that recognises exactly this CRT sequence, saturates `DelayCnt` (AX=FFFFh) and resumes after the `DIV`. The step file cannot work around it.

## IPX host role (doom, quake, rott, duke3d, heretic, hexen, descent, descent2, shadowwarrior, terminal)

**Result: not calibrated, for any of the ten titles.** The tool on this branch has no IPX role, and the acceptance case for that role needs both peers. No QEMU run was spent on it, because the tool cannot express such a run.

### What the code requires

1. **Staging refuses every role but single.** `dos_games.stage(..., calibrating=True)` requires `role: single` ("single gameplay exploration only", `scripts/test/dos_games.py:655`). `dos_gameplay.Session.stage` always passes `role: single`, and `dos_calibrate.py` has no role or IPX option. So an exploration cannot run `lan.host_executable`/`host_args` or start the DOS Box with `--network=ipx`.
2. **Promotion cannot add a host role.**
   - `dos_gameplay.promote` refuses a title whose `calibration` already exists ("gameplay calibration already present: never overwritten", `dos_gameplay.py:199`).
   - It writes `host: None, join: None` (`:204`).
   - Nine of the ten titles already carry a promoted single-player calibration (all except descent2), so none of them could gain a host checkpoint.
3. **The host case cannot pass alone.**
   - `acceptance_case(title, 'host')` adds `ipx-tx` and `ipx-rx` (`dos_games.py:805`). `ipx-rx` needs a frame from the other VM.
   - `acc-ipx-<id>` is a pair: `lan_runner.validate` requires exactly the host and join guests of one title (`lan_runner.py:52`). `run_pair` prechecks both roles before it launches either guest (`:127`).
   - The host-only result therefore stays NOT_RUN until the join role is calibrated too: `ipx_host_join_calibration_pending`, `dos_games.py:351`.
4. **For the symmetric titles, the host's "waiting for players" state is not a state the recipe can reach.**
   - DOOM's IPXSETUP waits in text mode ("Looking for a node"), before the game switches to graphics. The recipe waits for `fullscreen_request` up to 900 s and only then sends `host_input`.
   - The waiting state can only be passed with a second guest. A checkpoint taken there would not be "real multiplayer gameplay" either (`docs/validation/fx-games20.md` step 4: "A broadcast alone cannot substitute for a multiplayer gameplay checkpoint").
5. **`host_input`/`join_input` are key-only** (`validate_keys`, `dos_games.py:121`; `fx-calibrate-tool.md`). The asymmetric titles must open their menus after timed loads, which needs timed waits:
   - Descent spends about 100 s loading before its pilot prompt;
   - Descent II goes Multiplayer > Start Netgame;
   - Quake needs the menu or the console.

### What each title needs (from the pinned documents)

| Title | Host start | Join start | Symmetric | Prerequisite missing from the pinned tree |
| --- | --- | --- | --- | --- |
| doom | `IPXSETUP.EXE -nodes 2` (README.TXT "NETWORK PLAY") | same | yes; text-mode "Looking for node" until both are found | none |
| heretic | `IPXSETUP.EXE -nodes 2` (README.TXT) | same | yes | none |
| hexen | `IPXSETUP.EXE -nodes 2` (README.TXT: "This demo is multiplayer capable"); syntax by analogy with DOOM | same | yes | none |
| rott | `ROTTIPX.EXE` (the arguments are in the compressed README.EXE, unread) | same | launch yes; then a game master in Comm-bat | arguments unverified |
| duke3d | `COMMIT.EXE`, which starts `DUKE3D.EXE` | same | yes | `COMMIT.DAT`, written by SETUP's network menu, is not in the pinned tree; `DUKE3D.CFG` has `NumberPlayers = 2` |
| shadowwarrior | `COMMIT.EXE`, which starts `SW.EXE` | same | yes | `COMMIT.DAT` (as duke3d) |
| terminal | `COMMIT.EXE`, which starts `GAME.EXE` | same | probably | `COMMIT.DAT`; IPX support in the shareware edition unconfirmed |
| descent | `DCNTSHR.EXE`, then Multiplayer > Start Netgame (README.TXT section 3c) | `DCNTSHR.EXE`, then Multiplayer > Join Netgame | no; the host waits in a graphics menu | none |
| descent2 | `D2DEMO.EXE`, then Multiplayer > Start Netgame (README.TXT section 5) | Join Netgame | no; graphics | none |
| quake | `QUAKE.EXE -listen 2 +map start` (TECHINFO.TXT) | `QUAKE.EXE`, then `connect` to the host node, or Multiplayer > Join Game | no; graphics | none (`PDIPX.COM` is not needed with the VMM IPX API) |

### What the tool needs before these roles can be calibrated

This is the lead's decision, recorded here as findings.

1. **A pair exploration.** `explore --gameplay --ipx` runs `acc-ipx-<id>`'s two guests through `lan_runner.run_pair`, each with a gameplay calibration session that captures its own checkpoint and input screens. It needs two slots and MemAvailable of at least 4 GiB, which `run_pair` already checks.
2. **Step-file fields** for `host_args`, `join_args`, `host_executable`, `join_executable`, `host_input`, `join_input` and a host and a join region, all in `steps_identity`.
3. **Timed waits** in `host_input`/`join_input`, with the grammar of `enter`.
4. **A promotion** that adds `host`/`join` to an existing calibration of the same image. It must keep the never-overwrite rule for each role.
5. **For duke3d, shadowwarrior and terminal:** a reviewed SETUP network step that writes `COMMIT.DAT` (Network, two players), then a re-pin of the installed tree.

## Sources

- Borland Pascal 7 CRT `Delay` calibration and Runtime error 200 on fast CPUs:
  <https://people.cs.nycu.edu.tw/~tsaiwn/sisc/runtime_error_200_div_by_0/www.merlyn.demon.co.uk/pas-wait.htm>,
  <https://people.cs.nycu.edu.tw/~tsaiwn/sisc/runtime_error_200_div_by_0/www.merlyn.demon.co.uk/pas-r200.htm>,
  <https://celestrak.org/software/satellite/error200.php>,
  <https://wcipeg.com/wiki/PEG:TP7_divide_by_zero_bug>.
- Jazz Jackrabbit and Runtime error 200 on Pentium II-class CPUs (TPPATCH):
  <https://www.vogons.org/viewtopic.php?p=365845>.
- MPU-401 reset in UART mode: DOSBox Staging `src/hardware/audio/mpu401.cpp`, `MPU401_WriteCommand` and `MPU401_ReadStatus`
  (<https://github.com/dosbox-staging/dosbox-staging/blob/main/src/hardware/audio/mpu401.cpp>).
- IPX launch documentation in the pinned installed trees:
  - DOOM `README.TXT` "NETWORK PLAY" (`IPXSETUP.EXE -nodes`, `-port`);
  - Heretic `README.TXT`;
  - Hexen demo `README.TXT` ("This demo is multiplayer capable");
  - Descent and Descent II `README.TXT` section 5 (Multiplayer, Start/Join Netgame);
  - Quake `TECHINFO.TXT` (`-listen`, `-ipxport`, `connect`).
