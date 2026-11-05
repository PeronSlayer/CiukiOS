# fx-acc23: Duke II delivered audio and Cosmo normal return

Research checked after `date -Iseconds`: 2026-11-05T09:40:30+01:00.
This record analyses supplied img23 evidence and host regressions. It does
not qualify a new image or claim either acceptance case passes at runtime.

## Primary sources and decisions

- [Creative Sound Blaster Hardware Programming Guide](https://pdos.csail.mit.edu/6.828/2018/readings/hardware/SoundBlaster.pdf),
  sections 3-6, 3-13 through 3-16 and chapter 6: compressed DMA counts bytes;
  75h/77h/17h start 4/2.6/2-bit reference blocks; 74h/76h/16h continue
  without a new reference; 7Dh/7Fh/1Fh provide auto-init. The fx-acc18
  implementation already handles these nine commands. Retain its decoder,
  sample clock and reference lifetime; retain the delivered-audio gate.
- [Duke2Reconstructed UNIT2.C](https://raw.githubusercontent.com/lethal-guitar/Duke2Reconstructed/main/SRC/UNIT2.C),
  `ReadOptionsFile`/`WriteOptionsFile`, and
  [PLAYER.C](https://raw.githubusercontent.com/lethal-guitar/Duke2Reconstructed/main/SRC/PLAYER.C),
  `ReadInput`/`UpdatePlayer_Shooting`: default Ctrl is jump, Alt is fire.
  The pinned installed options independently confirm scan codes 1Dh and
  38h. Require deliberate repeated fire in scored play, rather than expecting
  incidental digital effects from looking up or jumping.
- [Cosmore game1.c](https://raw.githubusercontent.com/smitelli/cosmore/master/src/game1.c),
  `KeyboardInterruptService`, `GameLoop`, `ProcessGameInput`, `TitleLoop`
  and `InnerMain`, and
  [game2.c](https://raw.githubusercontent.com/smitelli/cosmore/master/src/game2.c),
  `WaitSpinner`/`PromptQuitConfirm`/`CheckHighScoreAndShow`: gameplay samples a key table after at
  least 13 ticks at 140 Hz, plus rendering work. The prompt waits for
  release, then another make. Confirming an in-game quit shows the Hall
  of Fame, even without a new high score, before returning to the title.
  Retain Enter to dismiss that table, then Q/Y to terminate from title/menu.
  Use explicit bounded physical holds for this slow sampled-input route.
- Windows 98 Resource Kit, read-only local
  `/home/peronslayer/Desktop/CiukiOS/build/rskt/wrkc28_4.htm`, Virtual
  Machine Manager and Process Scheduler: DOS VM resource/scheduling
  behaviour is distinct from NT NTVDM. Keep the existing VM architecture,
  memory limits and keyboard transport policy. Foreground CPU progress
  proves execution, not that an application sampled a particular key.

The original DSP firmware and RigelEngine decoder URLs cited in fx-acc18
were also attempted through the web tool but returned cache misses. They
are historical fx-acc18 references, not newly verified sources here. No
upstream code or game bytes are vendored.

## What the supplied evidence proves

Both cases use image SHA-256
`d205d786c7dd7e61e2e549caf81a2500f433a81431c9c310e43c5c039fb7136f`,
build `04876b5551dc`, profile `qemu-t23` (Pentium III, TCG, 512 MiB,
`icount=shift=1,sleep=on`). Their result records report zero dropped serial
lines. Complete supplied artifacts remain under
`build/codex/acc23-runs/`.

### Duke Nukem II, run 49372db5, VM 1 / generation 8107

- Serial 623 attaches DSP 4.05. Line 1155 reports
  `play_dma=1 hz=7042 units=3477`; this proves channel, rate and initial
  byte count, not which DSP compression command played. Ordinary boot
  does not emit the verbose `sb state=... cmd=...` records. There is no
  observed command-by-command trace in this evidence.
- PCM first gains energy at line 1166. By line 1857 its two channels each
  have energy 2,043,969,264,928 and 585,351 nonzero frames. Both remain
  unchanged through line 2552 while PCM publication frames advance.
  This disproves blanket PCM-output silence on img23; without command
  records it cannot establish which compressed formats delivered audio.
- Scored play starts at 294.929 s and ends at 326.962 s in the result.
  Its 960,000-frame PCM delta is exactly zero energy/nonzero on both
  channels. OPL and sink each have energy 70,595,322,340 and 875,613
  nonzero frames per channel, with zero starvation/FIFO/halt deltas.
  The actual sink waveform also passes. The rejection is correct: earlier
  intro/entry PCM cannot certify digital effects during gameplay.
- The only scored key records are extended Up (2030) and Ctrl (2031),
  with live exposure 82,299/74,842 us and no synthetic hold or loss.
  Normal return (2555) and clean lifecycle cleanup (2564) both occur.
  The gameplay screenshot shows an active level; the final capture is
  the desktop. This is an inadequate stimulus, not evidence for a new
  decoder defect or a wrong energy threshold.

Static inspection of the pinned local media corroborates the decision.
`NUKEM2.-GT` stores Up/Down/Left/Right/Jump/Fire as
48h/50h/4Bh/4Dh/1Dh/38h, and SB effects are enabled. `NUKEM2.CMP`
contains 18 SB VOC entries: codec 1 x14, codec 2 x2, codec 3 x1 and
uncompressed codec 0 x1. `SB_1.MNI` (normal shot) is present; `SB_14.MNI`
(jump) is absent. No asset/configuration changes were made.

The pinned `NUKEM2.EXE` hash is
`e31bfb7f1cf0cb9df0bd89bdeb3e9b3efd6541fe847f32366a403ed739596f1c`.
Scratch-only LZEXE decoding gives a 114,124-byte load module. Its data
segment starts at 198C0h; offset 199B4h holds reference command table
14h/75h/77h/17h followed by continuation table 14h/74h/76h/16h.
Code at 2BE8h selects DS:F4h or DS:F8h by the reference flag and indexes
by codec at DS:276Bh, then calls the DSP helper at 2A7Bh. These are
static supported paths, not proof of which commands ran in img23. Compare
them with `dosvm_sb16.c:sb_execute` and the nine-command host matrix.

### Cosmo, run bdee9fb8, VM 1 / generation 8183

- Serial 611 attaches the audio device; 944 establishes musical OPL
  writes. No `play_dma` or verbose DSP command record exists. PCM silence
  is expected for this OPL-only case. Scored OPL and sink each deliver
  960,000 frames, energy 26,474,568,383 and 952,489 nonzero frames per
  channel, with zero starvation/FIFO/halt deltas. Sink waveform passes.
- Q/Y/Enter/Q/Y all reach the guest: lines 1997/1998/2060/2161/2162,
  scan codes 10h/15h/1Ch/10h/15h. Q exposures are 58,047 and 53,607 us;
  Y exposures are 59,876 and 57,899 us. Every record is `why=live`,
  `hold=0`, `lost=0` with nonzero foreground CPU. Transport delivery does
  not prove a game-loop sample or a successful confirmation.
- No program-return, stop or cleanup record appears. The final screenshot
  is still gameplay, rather than a crashed return path. The 120 s returned
  wait fails correctly. The serial cannot distinguish a missed Q sample
  from a confirmation or Hall of Fame transition that did not complete.

`COSMO1.EXE` hash is
`9babfd342683bffea1cc272805f3beda54c2b1f2620c167688b6ac8bf38f6047`.
Scratch-only decoding gives 117,494 bytes. The original's load offsets
FF86h/FF8Dh wait for DS:A44Eh >= 13 then reset the tick counter;
FB03h/FB0Ah test Esc/Q at DS:58DFh/58EEh and FB11h calls the quit prompt.
This matches the reconstruction's sampled state and explains why a live
54--60 ms press can be missed. It does not establish the exact frame
phase in the supplied run. The host model reproduces the old Q exposure
falling entirely between samples and follows the required confirmation,
Hall of Fame and title/menu sequence. Longer physical holds address this
stimulus weakness; runtime attribution stays explicitly unresolved until
the lead's replay.

## Change and class audit

The input format accepts `{ "key": chord, "hold": seconds }`, with the
same 0.01--2 s bounds as acceptance actions. Every record counts toward
the existing 64-key limit. Wait and total-wait bounds remain unchanged.
A custom hold cannot spill into following plain keys; their default
200 ms timing and one-second pauses are preserved. There is no title
recognition, new hold threshold or new panic path in the kernel.

Duke II retains Up/Ctrl then fires Alt five times, each held 0.5 s and
separated by normal release pauses plus two-second waits. Cosmo holds Q
for one second and Y/Enter for 0.5 s, retaining its complete key sequence,
two confirmations and waits. These are host-time stimuli, not measured guest
sampling guarantees. Screens and serial exposure on replay must qualify
them. The normal-return and cleanup checks remain required.

The class audit covers all twenty catalog play/quit sequences, generated
single-player and IPX recipes, shared exploration expansion and original
installer records. All other single-player inputs retain their previous
generation byte for byte. Nineteen titles previously used only Up/Ctrl in
play; Shadow Warrior also unpauses first. This shared template does not
by itself guarantee a digital effect for every title. Only Duke II's
incorrect fire binding is established here; do not change other titles'
controls without their own evidence. The full sampled-state exposure
inventory in fx-acc18/fx-acc21 remains applicable. Existing queued-key,
live-dialog and six-route keyboard regressions are retained.

The compressed-audio audit reuses the existing known-answer/reference,
continuation, auto-init, boundary exit, reset/replacement and partial-byte
pause cases for all three formats. No decoder change follows from a
silent scored window that sent no digital-fire stimulus.

The old complete-recipe promotion hashes were
Cosmo `299864e1638a52c664baeb0f8e36cccbbb78309b8d962fec830a227418997baa`
and Duke II `460a7f0028fbd4f7c508075947ed0d03d5e5f35e1aa4131d71fe699a448028b5`.
Both catalog calibrations are cleared and both exploration plans are
`verified: false`. The original evidence is preserved in Git and the
supplied result records. A changed recipe cannot reuse its old review.
Hocus's expected calibration-image mismatch requires lead recalibration;
no Hocus input or acceptance check was changed.

Exact host commands/results, lead exploration/promotion/acceptance commands
and outstanding sanitizer/runtime work are in
`build/codex/fx-acc23-report.md`.

## Round 2: Blake Stone scored digital effects

Research checked after `date -Iseconds`: 2026-11-05T10:22:43+01:00.
The additional supplied run is `3d72ebbf`, VM 1 / generation 8149, on
the same img23 SHA-256 and build recorded above. Its result has zero
dropped serial lines. Gameplay, normal return and lifecycle cleanup pass;
only delivered-audio fails. The complete evidence remains under
`build/codex/acc23-runs/acc-dos-blakestone/`.

### Sources, implementation comparison and decision

- The [original released 3D_PLAY.C](https://raw.githubusercontent.com/johndrinkwater/blake-stone/master/3D_PLAY.C),
  `PollKeyboardButtons` / `PollControls`, polls `Keyboard[buttonscan[i]]`
  once per frame and remembers the preceding sampled button state. Its
  default attack binding is Ctrl. The
  [released 3D_AGENT.C](https://raw.githubusercontent.com/johndrinkwater/blake-stone/master/3D_AGENT.C),
  `T_Player` / `GunAttack`, requires a new sampled attack edge and plays
  `ATKAUTOCHARGESND` for the starting AutoCharge pistol, including misses.
  Attack animation precedes the shot and
  [3D_DEF.H](https://raw.githubusercontent.com/johndrinkwater/blake-stone/master/3D_DEF.H)
  specifies a 50-tick recharge. These original sources are for Planet
  Strike, not a byte-identical reconstruction of this Aliens of Gold
  executable. The [maintained Aliens of Gold/Planet Strike implementation](https://raw.githubusercontent.com/bibendovsky/bstone/master/src/bstone/src/3d_agent.cpp)
  retains this weapon/sound relationship; it is corroboration, not proof
  of the exact original executable's input timing.
- [Original ID_SD.C](https://raw.githubusercontent.com/johndrinkwater/blake-stone/master/ID_SD.C),
  `SD_PlaySound`, `SDL_SBPlaySeg` and `SDL_StartSB`, routes mapped digital
  effects to unsigned single-cycle 8-bit DMA (DSP 14h), with time constant
  114, yielding 7,042 Hz, in segments bounded by DMA and asset pages.
  The [Creative hardware guide](https://pdos.csail.mit.edu/6.828/2018/readings/hardware/SoundBlaster.pdf),
  DSP commands 14h/40h, specifies that PCM path. Repository
  `src/kernel/vm/dosvm_sb16.c:sb_execute` implements it independently of
  the nine Creative ADPCM commands inspected in round 1. Do not change
  ADPCM decoding on evidence that does not identify a compressed command.
- The Windows 98 Resource Kit's local read-only `wrkc28_4.htm`, Virtual
  Machine Manager and Process Scheduling, was reread. A running DOS VM
  and its foreground CPU progress do not establish an application-level
  key sample. No VM architecture, scheduling or memory policy change
  follows from this evidence.

The pinned `CONFIG.BS1` binds attack to scan 1Dh at file offset 2C0h;
sound/music/digital modes at 2A8h/2AAh/2ACh are 2/1/3. Its SHA-256 is
`54cbc70c48d862b0b33a31109e4c71dc25c82a6a2e0f5c714ec69ab260f1fd95`.
The installed `BS_AOG.EXE` matches the pinned hash
`ce2ea135dae9bbbdb75a8e8cd827f1adb8e79c4b65611e569e2b4485713afcfd`.
No media or configuration is changed.

Static inspection of the pinned original establishes a second, decisive
stimulus defect: AutoCharge sound 23 has **no digital mapping**. A correctly
sampled Ctrl shot or left mouse attack can therefore be AdLib-only. The
earlier PCM increment cannot be attributed to those Ctrl presses; level
entry and combat sounds must be distinguished.

Decision: retain `audio: both`, OPL music, the existing scored window and
all energy/channel/duration/freshness/fault checks. Replace the isolated
scored shot with bounded forward-and-fire bursts down the starting
corridor, engaging guards whose responses can produce mapped digital
effects. Merely lengthening stationary Ctrl presses is insufficient.
Clear the old complete-recipe calibration and require new lead review.
This corrects a proven-wrong assumption about the starting weapon; it
does not prove which application sample the short Ctrl reached or exclude
a later PCM fault. A continued failure after qualified combat needs
verbose DSP start/complete/IRQ/DMA evidence.

### Original executable and asset inspection

Scratch-only LZEXE decoding gives a 328,192-byte load module. Its data
segment starts at load offset 41B20h. All offsets below are load-module
offsets, not offsets in the packed file. No game bytes are added to Git.

- Default attack/control scans at 42BD2h are 1Dh/38h/36h/39h/02h...
  `PollKeyboardButtons` at 13CE9h indexes DS:10B2h, tests the word key
  table at DS:3B47h and writes DS:C5B4h. Code at 1410Ah copies sampled
  state to DS:C5C6h and clears the current state. Code at 1FEF5h requires
  current attack nonzero and previous attack zero before `Cmd_Fire`.
  This confirms sampled-state semantics in this exact Aliens of Gold
  executable, independently of the Planet Strike source.
- `GunAttack` at 1FA7Bh selects sound 23 for AutoCharge (1FAACh), 24 for
  pistol (1FABDh), 26 for burst rifle and 11 for ion cannon. Its switch
  emits the sound before target selection. Recharge is set to 50 at
  1FDADh. AutoCharge does not itself call `MakeAlertNoise`.
- Initialization at 29F4Fh fills `DigiMap` (DS:584Dh) with -1. Setup at
  93BCh consumes byte pairs from load offset 365B0h until sentinel 100.
  Those pairs contain 24->1, 26->2, 16->7, 17->8, 18->3 and 19->4,
  but **no 23**. The zero-filled on-disk `DigiMap` storage is not its
  initialized runtime content. `SD_PlaySound` at 2A8B9h tests this map
  before choosing the digital path. The actual DMA starter writes DSP
  14h at 29356h, followed by the length-minus-one bytes.
- The pinned `VSWAP.BS1` contains non-silent mapped samples. For sound
  IDs 16/17/18/19, digitized sample IDs are 7/8/3/4 and byte lengths are
  7,492/22,828/7,257/10,600. All have nonzero unsigned-PCM energy and
  non-midpoint samples. The pistol's sample 1 has 11,263 bytes. This
  edition has digital audio; changing the case to OPL-only would drop
  real coverage and is rejected.
- RLEW decoding of the pinned `Game1_Floor1` map gives spawn (37,54),
  facing west, and an open corridor on row 54. Patrol guard markers are
  (20,54), code 114, and (22,54), code 148 (medium/harder). The
  [original map object dispatcher](https://raw.githubusercontent.com/johndrinkwater/blake-stone/master/3D_GAME.C)
  identifies those as Rent-a-Cop patrols. Forward motion toward combat
  supplies a gameplay stimulus absent from the old almost-stationary
  recipe. Actual guard engagement and delivered PCM need lead captures;
  the host model does not simulate enemy AI or certify a guest-speed bound.

### What the evidence proves

- Serial 620 attaches DSP 4.05; 970 reports musical OPL writes. Line 1573
  reports `play_dma=1 hz=7042 units=4096`, before scored play. PCM first
  gains energy at 1580; by 1590 each channel totals energy 19,956,487,442
  and 33,337 nonzero frames. Those totals stay fixed through 1980.
  Thus actual PCM was published before play, rather than merely a DMA
  marker. The log has no verbose `sb state=... cmd=...` records: the
  original source suggests 14h, but the observed marker alone cannot
  distinguish PCM from compressed playback or enumerate later commands.
- The gameplay checkpoint shows a live level with the starting pistol,
  100% health and a ready charge. Play runs from 256.251 to 316.657 s
  (final output snapshot 316.744 s). Each path publishes 960,000 frames
  at 48 kHz in the measured delta. PCM energy/nonzero increments are
  exactly zero on both channels. OPL and sink each gain 29,502,527,159
  energy and 954,363 nonzero frames per channel. Starvation/FIFO/halt
  deltas are all zero and the captured sink waveform passes. Music
  therefore cannot substitute for a digital gameplay effect.
- The sole scored Up/Ctrl records are lines 1622/1623, exposures
  37,479/46,129 us, `why=live`, `hold=0`, `lost=0`. Their IRQ1 make/break
  transport succeeds, but neither record certifies a frame sample.
  A brief left mouse click also occurs; mouse attack uses sampled button
  state in the original source, so that click is not proof of firing.
  Two earlier Ctrl records (1577/1578) coincide with the entry PCM:
  one live 29,754 us and one queued 128 us with a 200,000 us hold.
  The static sound map rules out attributing that PCM to AutoCharge alone.
- Normal program return is line 1993 and clean lifecycle cleanup is
  2002 (`result=0 data_loss=0 retained=0`). The final screenshot is the
  desktop. No quit-path or blanket PCM-delivery failure is established.

### Change, regression and class audit

Blake Stone retains its entry, initial Up, mouse exercise and complete quit
sequence. Scored play now holds Ctrl+Up five times for two host seconds
each, with release and a three-second wait between bursts. The host model
varies all 520 sampling phases across 60/100/160/200 ms intervals at
quarter guest speed, including sampled release and AutoCharge recharge.
The old isolated tap can miss every sample and moves very little; the new
plan supplies at least four sampled fire edges and two seconds of sampled
forward movement in every modeled phase. These are stress parameters,
not measured guest-time bounds; lead captures must establish combat and PCM.

The old Blake Stone complete-recipe identity is
`4241505401051e994b73b7aaaa180f9523503de20f442876f63f6de4e0e101ba`.
Its catalog calibration is cleared and gameplay plan becomes unverified.
The gate regression explicitly keeps a nonzero cumulative entry-PCM
total fixed during play and verifies that both silent PCM channels fail
despite sustained OPL/sink delivery. Entry audio cannot satisfy this gate.

The round 1 audit identified nineteen Up/Ctrl-only play recipes and the
sampled-input consumers in fx-acc18. This additional failure establishes
Blake Stone's wrong assumption that a stationary AutoCharge shot certifies
digital effects, plus its short exposure, not incorrect controls for all
other games. Only its single-player generated case changes in round
2. The remaining 82 cases, all non-play actions and every acceptance
predicate/timeout retain their round 1 values. No kernel/SDK/ABI change,
new panic path or vendored code is introduced.
