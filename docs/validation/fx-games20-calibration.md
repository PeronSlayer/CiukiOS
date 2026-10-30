# fx-games20 calibration: installer exploration record

Calibration loop of `docs/validation/fx-calibrate-tool.md` on the integration 11b
image (`/home/peronslayer/Desktop/CiukiOS-wt-integ11b/build/f0/ciukios.img`,
SHA-256 `89c2f27879cbfaea4fe7459c927ff06758f698c6b06abb5d0e05825970e2a488`),
profile `qemu-t23`, 2026-10-29. Every run is `scripts/test/dos_calibrate.py explore
--title <id> --image <that image> --replace`; captures in
`build/calibration/<id>/`. Only the pinned shareware, demo and freeware archives
were staged; no game file is in a tracked path. A step is marked
`"verified": true` only where its PNG was checked. `promote` and `pin-installed`
are left to the lead.

## Cross-title findings (step files)

1. **Apogee/3D Realms ZIP-SFX installers need a writable source.** The script
   embedded in INSTALL.EXE (strings of the pinned member) for duke2, blakestone,
   hocus, raptor, rott, wacky, duke3d, shadowwarrior and terminal starts with
   `RENAME: "$sourcedir$\<name>.shr" "$sourcedir$\<name>.exe"`, installs
   `FILE: "<name>.exe", self-extract` and ends with
   `RUNATEXIT: "rename $sourcedir$\<name>.exe <name>.shr"`. From the read-only
   `D:\SYSTEM\MEDIA\<DIR>` the rename fails and the installer stops with
   "File not found on the install disk: dn2sw10.exe" (duke2, lead batch,
   `build/calibration/duke2` first run, step 08). This is the installer's own
   requirement (a floppy or hard-disk source), not a D: defect: a Windows 98 DOS
   box installing from a CD-ROM fails the same way. The step files therefore copy
   the media to `C:\MEDIA\<DIR>` (`MD`, `MD`, `COPY D:\SYSTEM\MEDIA\<DIR>\*.*`)
   and start INSTALL.EXE there. Staging itself is unchanged (read-only D:), and the
   copy lands in the desktop C: journal outside `C:\GAME\<DIR>`. The
   `install20.json` phase command still names the D: path; the lead decides
   whether the plan should name `C:\MEDIA\<DIR>\INSTALL.EXE`.
   The DCL installers (wolf3d, keen4, cosmo, biomenace: `FILE: "<name>.shr"`
   without self-extract or RENAME) only read their source and run from D:.
2. **One command per step.** Typing a second command while COMMAND.COM still
   runs the first overflows the 15-key BIOS keyboard buffer: `MD C:\MEDIA` +
   `MD C:\MEDIA\DUKE2` + `COPY …` typed in one step reached the shell as
   `MD C:\MEDIA\DUKCOPY D:\…` ("Syntax error", duke2 second run, step 02).
   On d12a0978 the same happened to `C:` + `CD \MEDIA\DUKE2` (arrived as
   `CD \MEDIA\DU`) and to the very first command right after the DOS Box opened
   (duke3d: `SET BLASTER-A22MD C:\MEDIA`). Every command is now its own step;
   each step file starts with a no-input step that waits for the prompt, and
   commands, installer prompts, copies and extraction use the tool's `idle`
   settle (2026-10-30): the step ends only when the VM's `[dosvm] perf` records
   show the guest waiting for input again (idle_28/2f at the prompt, idle_16 for
   an INT 16h key wait) and the screen is quiet. During duke2's copy the records
   read `exits=0 busy_pm≈500 idle_28=0`; at the prompt `idle_28≈34`. Game
   screens, with their own keyboard handlers, keep `quiet` settles.
3. **Descent and Descent II** (Parallax INSTALL.EXE): the directory field
   follows a fixed `C:\` prefix (default `GAMES\DESCENT`, `GAMES\D2DEMO`); typing
   the full target produced `C:\C:\GAME\DESCENT` and `C:\C\GAME\DESCENT2`. The
   steps type `GAME\<DIR>` only; then "Create it?" Yes, "Install …" menu, extraction.
4. **De-ICE (doom, heretic, quake INSTALL.BAT)**: "Which drive to install to?"
   takes one letter without Enter; then "Enter directory name to copy into."
   (default from the .DAT `PATH=`), then "That directory does not exist! Create
   it? Press 'Y' …". The lead batch stopped at that prompt (no `y`). On
   d12a0978 a lowercase `c` gave `?\DOOMS` / `?\HERETIC`, and after `y` "That
   directory is invalid!" (doom `9cfea55f`, heretic `ab6605cf`, steps 03–05);
   the steps now type `C` and `Y` (shift).
5. **BLASTER.** The desktop DOS VM emulates the factory SB16
   `A220 I7 D1 H5` (`src/kernel/vm/dosvm_audio_state.h`, `DOSVM_SB_IRQ 7`); the
   drafts' `I5` is replaced by `SET BLASTER=A220 I7 D1 H5 P330 T6`, and sound
   setups are to select IRQ 7.
6. **Orderly close** (lead, 2026-10-29 23:06): every step file ends with `EXIT`
   so the DOS Box closes and seals the desktop C: journal before the teardown.
   On this image the first EXIT (solo duke2 run `c1e051e5`) produced
   `[dosvm] lifecycle stage=stop vm=1 generation=7383 reason=0`, and the old tool
   ended the session on that record before the cleanup/seal, leaving the step
   `not_run`. The tool now waits for the cleanup record on that final step
   (`docs/validation/fx-calibrate-tool.md`, "Orderly close").

## Round 1 product defect (image 89c2f278…): a slow DOS write revokes the C: write gate

The installers cannot finish on this image. Any DOS write larger than a few
KiB to the desktop DOS Box's C: fails in the guest with FreeCOM "Unable to
write to file … probably disc full? / Error writing to drive C: DOS area:
write-protection violation attempted (A)bort, (R)etry, (F)ail?". After that the
whole session stays read-only.

| Run | Write | Serial records (in order) |
| --- | --- | --- |
| hexen `0b55387c` (lead batch, 6 guests) | CALCOPY: DM.DOC (6,437 bytes) passes, DM.EXE (21,484) fails | `readonly reason=transaction_durability file=G0K2893ef…COW cluster=0`; `… file=tango.cis`; `readonly reason=write_error file=DM.EXE` |
| duke2 `9c3ba2f3` (5 guests) | `COPY D:\SYSTEM\MEDIA\DUKE2\*.* C:\MEDIA\DUKE2` (DN2SW10.SHR, 1,074,843 bytes) | same three records, `write_error file=DN2SW10.SHR` |
| **duke2 `c1e051e5` (alone, no other guest)** | same COPY | same three records; screen `build/calibration/duke2/04-original-installer-3.png` |
| blakestone `222ecdcf` (5 guests) | COPY BSSW30.SHR (1,424,521 bytes) | `readonly reason=write_error file=BSSW30.SHR` |
| descent `f78335f5` (5 guests) | the installer's unarchiver writes C:\GAME\DESCENT\4GWBIND.EXE | `readonly reason=write_error file=4GWBIND.EXE`; "Error unarchiving files" |
| descent2 `3f134707` (5 guests) | unarchiver writes README.TXT | `transaction_durability` (.COW, tango.cis), `write_error file=README.TXT`; "Error unarchiving files" |

The desktop also shows "Storage is read-only: C: read-only volume |
transaction_durability; cluster=0; file=tango.cis". The solo run rules out host
load as the cause.

Code reading (no kernel change made here; the lead's directive fx-wgate owns the
fix):

- `src/kernel/vm/dos_file.h`: `DOS_FILE_BUDGET_US 2000000`. Every INT 21h
  file request through the unified IFS (`dos_unified_ifs.c` `request()`) runs
  in a VFS request scope with a 2 s deadline.
- Inside that scope the nested FAT writes go through the DOS disk provider
  (`dosvm_disk.c` `provider_write` → `dos_save_write`, `provider_flush` →
  `dos_save_commit`) into the journal file on the native volume.
- `src/kernel/fs/cache.c` `barrier()` sets `durability_lost` for any error,
  including the request's own wait timeout or cancellation from
  `fs_event_wait_request`. `src/kernel/fs/fat.c` `transaction_durable()` turns
  any non-EROFS barrier error into `FAT_RO_WRITE_ERROR` and
  `fat_revoke_write("transaction_durability")`.
- `write_error()` exempts `VFS_ETIMEOUT`/`VFS_ECANCELLED` only inside a
  transaction; elsewhere it revokes with `write_error`.
- `src/kernel/vm/dos_save.c` `save_io()` and `dos_save_commit()` call
  `save_failed()` on any write or flush error, so the journal stays failed
  (`s->failed` → EIO) for the rest of the session.

## Round 2: image d12a0978 (fx-wgate, fx-dosc-commit), 2026-10-30

Image `d12a0978…` (integration 11b rebuilt from `b04923b1b`). No `readonly`
record appeared in any run: request deadlines no longer revoke the write gate,
and journals are committed lazily and sealed at an orderly close. The tool's
orderly EXIT close matched on every run whose DOS prompt was reached again
(`[dosvm] lifecycle stage=stop … reason=0`, `stage=cleanup … result=0
data_loss=0`).

**Installed trees** (copied from the desktop C: journal; compared in memory
with the host reference payload of the pinned archive; nothing pinned):

| Title | Run | Tree | Notes |
| --- | --- | --- | --- |
| wolf3d | `f70f483a` | 12/12 reference files identical | DCL extraction step 297 s |
| biomenace | `1bfc8803` | 14/14 identical | extraction 219 s; the game hangs at start (below) |
| cosmo | `fd1d9e62` | 5/5 identical + `COSMO1.SVT` (game) | extraction 441 s |
| hexen | `aeab093d` | 10/11 identical + `HEXEN.CFG` (SETUP); `HEXEN.WAD` missing | the 10.6 MB COPY short write |
| keen4 | `258c8542`, `537e509a` | 7/7 identical | extraction 167 s; detection, intro, title, Main Menu, Configure and Sound Effects menus work |
| jazz | `8cc75434` | 78/78 identical | CALCOPY 895 s for 3.3 MB (no member above about 230 KB, so no short write) |

**Product defect: a large DOS write ends short after 30 s.** FreeCOM `COPY` of
a 1.0–1.4 MB file to C: fails with "Unable to write to file …; probably disc
full? (N bytes required)" (duke2 `267fc4e8`, blakestone `0a94c57c`, alone:
duke2 at 01:42–01:44; hexen's 10,644,136-byte HEXEN.WAD). During the solo copy
the VM stays inside the write for about 45 s (14 perf records with `exits=0
busy_pm≈500 idle_28=0`), and the ATA counter rises by about 6,700 commands.
`dos_unified_ifs.c` `do_rw()` returns the partial count when a write request
ends after part of the data (`DOS_FILE_WRITE_BUDGET_US` 30 s), and FreeCOM
reports a short write as disc full. Lazy commits also time out under load
(`[dosvm] lazy-commit … error=-205`, VFS_ETIMEOUT). Small installer writes
complete, but slowly: wolf3d's 1.3 MB took 297 s, cosmo's 2 MB 441 s, and
descent2 reached about 50 % of its extraction in 1200 s with 6 guests. The
lead's directive fx-dosperf (Windows 98 write-behind) owns the fix; the nine
ZIP-SFX titles wait for it.

**Product defect: De-ICE cannot use C:.** De-ICE 1.2 (doom, heretic) and 1.4
(quake) accept the drive letter `C` but show the target as `?\DOOMS` /
`?\HERETIC` / `?\QUAKE_SW` and, after `Y`, "That directory is invalid!"
(doom `5dda323c`, heretic `71ed1bd7`, quake `265ea246`; also with the uppercase key).
`TRUENAME C:\`, `TRUENAME C:\GAME` and `TRUENAME D:\SYSTEM\MEDIA\DOOM`
return the normal paths in the same session (doom steps 03–05), so INT 21h
AH=60h is not the cause. De-ICE uses another drive query that the redirected C:
answers unlike a local drive (candidates: AH=32h/1Ch drive parameters, IOCTL
4408h/4409h).

**Observation: Bio Menace hangs at its start.** BMENACE1.EXE shows its
detection screen ("Initializing...Please Wait" blinking; memory fields stay
`xxxxx`) for more than 15 minutes; keys have no effect. The VM reads port 201h
(the game port) about 10,000 times per perf record. With no joystick the
virtual port keeps the axis bits at 1, as real hardware does. Commander Keen 4
starts normally on the same image (detection with real figures, "Ready - Press
a Key", intro, title, Main Menu).

**Observation: Cosmo starts slowly.** COSMO1.EXE shows a black 320×200 window
for about 8 minutes (port 20h and timer exits dominate, 74 % busy), then runs
normally (intro, title, credits, demo playback).

**Step-file findings of this round:** the De-ICE drive key is typed as `C`;
every command is its own step after a prompt-ready wait; installer prompts,
commands, copies and extraction use `idle`; the Apogee installers show their
web-page popup during the extraction and end at "Thanks for installing …",
so one Enter returns to DOS (the installer leaves `C:\GAME\<DIR>` current).
Keen 4: Esc at the title opens the Main Menu on New Game, down ×3 reaches
Configure, the Sound Effects menu opens on the current choice
(AdLib/SoundBlaster), Enter selects and the submenu stays open (Esc returns),
Esc at the Main Menu asks "Really quit? Press Y". Wolf3D's Sound menu shows the
detected defaults (AdLib/Sound Blaster effects, Sound Blaster digitized sound,
AdLib/Sound Blaster music); its menus poll the key state per frame, and 60 ms
presses were missed (Esc ignored, two of seven downs lost), so game keys are
now held 0.2 s, 0.8 s apart. Jazz SETUP: Select Sound Card / Instructions /
Exit and Save; the card list No Sound Card, Gravis Ultrasound, Pro Audio
Spectrum, Sound Blaster (Mono), Sound Blaster 16, Sound Blaster Clone, Sound
Blaster Pro, Exit. Cosmo: Enter steps through the Apogee screen, "A game by",
the title, credits and the demo; no main menu was reached yet.
Hexen SETUP's first run asks Controller Type (Keyboard only), Select Music Card
(Sound Blaster preselected), Select Sound FX Device (Sound Blaster
preselected), then shows the Main Menu. Wolfenstein's Options menu opens on
Read This!; the calibrated route is up ×4 to Sound, Enter, Esc, down ×7 to
Quit, Enter, Y.

## Round 3: image a41f1240 (fx-dosperf, fx-dosdrive, fx-gameport), 2026-10-30

Image `a41f1240974764a2e6b9fd86556f248eae84cbcd30e8e038ce8e07406f0a9b05`
(integration 11b with fx-dosperf, fx-dosdrive, fx-gameport, fx-wgate
amendments 2 and 3 and fx-q3resp round 1; lead smoke green). Runs from 03:27,
six guests at a time. The nine ZIP-SFX titles other than duke2 were not run on
this image (lead decision after the duke2 result).

| Title | Run | Installed tree (in-memory comparison with the reference) | Calibration state |
| --- | --- | --- | --- |
| wolf3d | `d96b7e55` | 12/12 identical + `CONFIG.WL1` (game) | complete; orderly close; all 25 steps verified |
| keen4 | `66f56443` | 7/7 identical + `CONFIG.CK4` (game) | complete; orderly close; all 31 steps verified (two `unmatched` settles on Enter keeping a selection: next run uses settles without `changed`) |
| biomenace | `30969291` | 14/14 identical (lazy commit; no orderly close) | the game still hangs at start (below) |
| cosmo | `bfbae853` | 5/5 identical + `COSMO1.SVT` | the game starts after about 5 min (8 min before); no menu reached with Enter or Q at the title |
| jazz | `0cbeb033` | 76/78 identical + `SOUNDCRD.INF`; `MDRV004D.MUS`, `MDRV005D.MUS` changed by SETUP | SETUP route: Select Sound Card, down ×4 to Sound Blaster 16, "BLASTER settings are ok. Accept them?" Yes (A220 I7 D1 H5 accepted), Playback Quality High; the run's route had one Enter too many and never reached Exit and Save |
| hexen | `44918bb0` | 10/11 identical; `HEXEN.WAD` missing | INT 24h write fault on the 10.6 MB COPY (below) |
| duke2 | `203d69a0` | 2/10 identical, `NUKEM2.CMP` an exact 1,597,208-byte prefix of 3,075,327 | the C:\MEDIA copy works (1 MB in 34 s); PKSFX write fault (below) |
| doom, heretic, quake | `8e60e3df`, `3bed6989`, `c0ad55ea` | none | De-ICE still shows `?\DOOMS` / `?\HERETIC` / `?\QUAKE_SW`, "That directory is invalid!" |
| descent | `a3acc74c` | not copied: the catalog named `DESCENT.EXE`; DIR shows 16 files, 6,587,115 bytes, with `DCNTSHR.EXE` | installer complete ("Installation successful. Press any key to enter setup utility."); HMI SETUP Main Menu, card list (Sound Blaster 16/AWE32 at down ×11) and music list seen; orderly close. The shareware 1.4 executable is `DCNTSHR.EXE` (`DESCENT.BAT` runs it); `games20.json`, `tracked.json` and playbook A corrected |
| descent2 | `26c804ea` | none | "Error reading descent2.adv. Press any key to continue.", then "Installation failed." after about 5 min of extraction (ATA 8140 → 18450); no serial record |

**Product defect: INT 24h write fault on long writes to C:.** With fx-dosperf a
1 MB COPY completes (duke2: about 450 ATA commands, 34 s for the step), but
writes that accumulate further end in "Error writing to drive C: DOS area: write
fault (A)bort, (R)etry, (F)ail?": hexen's `COPY /B` of HEXEN.WAD (10,644,136
bytes) after about 44 s of busy VM time with only about 520 ATA commands, and
PKSFX inflating duke2's NUKEM2.CMP after 1,597,208 bytes (the file in the
journal is an exact prefix). No serial record names the error; every file
written before the fault is byte-identical. The lead's directive fx-dosperf
amendment 2 owns the fix.

**De-ICE: a step-file error, not a drive defect** (lead and fx-deice,
2026-10-30 04:03). The `?` is De-ICE's input marker, character 10h (►), which
the DOS window's font draws as `?`. The directory field is prefilled with the
.DAT `PATH=` (`\DOOMS`, `\HERETIC`, `\QUAKE_SW`) and typed text is appended, so
the field became `\DOOMS\GAME\DOOM`; INT 21h AH=39h then failed with error 3
(MKDIR is not recursive) and De-ICE reported "That directory is invalid!". The
step files now create `C:\GAME` first, erase the prefilled field with exactly as
many Backspaces as it has characters (no End), type the target, Enter, then
`Y`. The round-2 "De-ICE cannot use C:" reading above is superseded; the font
glyph is a separate fix.

**Bio Menace capture** (diagnosis wrapper, step after BMENACE1.EXE, about 2 min
into the hang, `build/calibration/biomenace/12-sound-setup-3.hmp.txt`): all ten
`info registers` samples in V86 (EFLAGS 00020202, IF=1, CR3 052c2000), CS:IP
2b91:00A0 nine times and 2b91:0070 once; DS 3a42, ES 0070. INT 8 vector
(0:0020h) 2b91:0049. The words at DS:D3B4h/D3B6h read `0000 0000` at 03:33:44
and at 03:33:49 (both reads bracketed by dumps with the VM's CR3). The step's
perf records show port 201h read 10,004 times in one record, then timer=1576
and port 20h (EOI) 1799 in the next. The CPU therefore runs in the code
segment that holds the INT 8 handler while the clock words do not move. With
fx-gameport the game still hangs at "Initializing...Please Wait".

## Round 4: image 4e093628 (fx-dosperf amendments 1+2, fx-gameport amendment 1, fx-deice), 2026-10-30

Image `4e093628f3d2a9e50ad366da666daf7b7f4478008788996592f95b49cfd2c52f`
(lead smoke 4 PASS). All 20 titles ran, six guests at a time, from 04:50; Bio
Menace also ran once alone at 05:46. New in this image: `[dosvm] ifs-fail
fn= err= name= dos=` records name each failed redirector call.

| Title | Run | Installed tree | Steps verified | State |
| --- | --- | --- | --- | --- |
| wolf3d | `71f8a6fd` | 12/12 identical + `CONFIG.WL1` | 25/25 | calibrated: every settle passed, orderly close |
| keen4 | `7ca7c119` | 7/7 identical + `CONFIG.CK4` | 31/31 | calibrated: every settle passed, orderly close |
| jazz | `554ae206` | 77/78 identical + `SOUNDCRD.INF`, `MDRV004D.MUS` rewritten by SETUP | 18/18 | calibrated: CALCOPY, SETUP Sound Blaster 16 (BLASTER A220 I7 D1 H5 accepted), High Quality, Exit and Save, orderly close |
| biomenace | `e6b94535` (alone) | 14/14 identical + `CONFIG.BM1` | 31/31 screens | starts and runs alone (Main Menu, Configure, Sound Effects and Music AdLib/SoundBlaster, quit, order screen); one settle after the game's exit timed out (prompt idle after 76–123 s; the next file allows 240 s). With six guests (`df8dfdf1`) it hung at "Initializing" |
| cosmo | `5a7e5a3f` | 5/5 identical + `COSMO1.SVT` | 0 | Esc and F1 at the title only advance the attract loop; the menu is still to be found |
| descent | `2b69c2b8` | 17 files, **corrupt** | 0 | see below: do not pin |
| descent2 | `63afca53` | none | 0 | write fault on D2DEMO.HOG |
| hexen | `1f2a2ca4` | 10/11; HEXEN.WAD missing | 0 | write fault |
| doom, heretic, quake | `a0f15234`, `d46ca6b9`, `6a701d32` | none | 0 | the fx-deice route works (field erased, `\GAME\<DIR>` created, copying starts); write fault on the concatenated self-extractors DOOMS_19.EXE, HTIC_V12.EXE and RESOURCE.EXE |
| duke2, blakestone, hocus | `794cd714`, `c1c694d6`, `a0432830` | partial; NUKEM2.CMP, VSWAP.BS1, HOCUS.DAT truncated at 1,597,208 / 1,597,464 / 1,596,178 bytes | 0 | write fault during the PKSFX extraction (the C:\MEDIA copy of an archive below about 1.5 MiB works) |
| duke3d, shadowwarrior, raptor, rott, wacky, terminal | `e76e5e41`, `cd38c64d`, `68d3310a`, `d1483c47`, `f964a484`, `06ca8225` | none | 0 | the COPY of the SHR archive (1.6–13 MB) to C:\MEDIA fails: `err=-205 dos=29` (write fault; wacky, shadowwarrior) or `err=-11 dos=21` (drive not ready; duke3d, raptor, rott, terminal) |

**Product defect: writes stop about 1.5 MiB into one open file.** Every
failure is `[dosvm] ifs-fail fn=1109` (redirector write) with `err=-205`
(VFS_ETIMEOUT) or `err=-11`, raised as INT 24h. The data written before the
fault is byte-identical; the cut sits 1,570,816–1,597,464 bytes into the file
that is being written, independent of what the session wrote before (files that
were closed earlier are unaffected). Root cause (lead and fx-dosperf amendment
3, 05:58): a lost wakeup left the lazy commit idle while a growing open file
filled the journal buffer to its high watermark (3,072 sectors), and the write
timed out.

**Silent corruption: Descent.** The Parallax installer handles INT 24h itself
and continues after a failed write, so it reported "Installation successful"
while `ifs-fail fn=1109 err=-205` hit DESCENT.HOG (2×), DESCENT.PIG (4×) and
RLEPIG.PIG (2×). Against the archive member (DESCENT1.SOW, host read-back in the
scratch area), DESCENT.HOG in the journal is 2,286,525 bytes against 2,339,773:
identical for the first 1,570,816 bytes, then exactly 53,248 bytes (0xD000, one
write buffer) are missing and the rest follows contiguously. The 15 other files
that the first volume holds are identical. This tree must not be pinned.

**Other records.** descent and descent2 log `ifs-fail fn=6900 err=-22 dos=87`
(INT 21h AX=6900h, Get Disk Serial Number, refused on C:; a fx-dosdrive
follow-up). Directory lookups before creation (`fn=1105 err=-211`, `fn=110f/1116
err=-2`) are normal.

**Bio Menace under load.** In `df8dfdf1` (six guests) all ten samples sat at
2b92:00A0 with INT 8 = 2b92:0049, and each perf window had about 1,600 timer
exits and 1,650 port-20h EOIs, at busy_pm about 670. Alone (`e6b94535`) the
detection screen filled in ("Ready - Press a Key", Standard 350 KB, Extended
64 KB, Total 414 KB) and INT 8 moved to 2b92:06B4. The start therefore depends
on host load (the lead's fx-gameport amendment 2 bounds the IRQ0 backlog).

## Round 5: image 598f8e16 (fx-dosperf amendment 3, fx-dosdrive amendment 2, fx-cp437), 2026-10-30

Image `598f8e160d12cd090856ad0511fa6fa5c4157818769b58e7592ffe36a4ffea24`.
Runs from 06:28. The large-file titles were stopped at the lead's request once
the write fault was seen again (06:45); the small titles ran to the end.

| Title | Run | Result |
| --- | --- | --- |
| wolf3d, keen4, jazz | `7d1732bb`, `d08fa6a9`, `03e14cd3` | complete, orderly close, every settle passing; the trees match the committed pins (`games20.json` `installed.files`) exactly |
| biomenace | `bad32bdb` (with five other guests) | the game started (detection with real figures, "Ready - Press a Key", menus, quit); tree 14/14 + `CONFIG.BM1`; two post-exit settles unmatched (blinking order-screen text keeps the screen from reading quiet; the next file uses fixed 20 s waits for those three commands) |
| cosmo | `d7d48ff4` | tree 5/5 + `COSMO1.SVT`; waiting 20 s at the title, then B, Esc and Q, still did not leave the attract loop (credits, demo levels) |
| hexen | `78417db1` | `ifs-fail fn=1109 err=-205 name=HEXEN.WAD`; no `lazy-defer` record in the log |
| duke2 | `41b3d6b4` | `lazy-defer reason=capacity committed_bytes=2659840 pending=3125`, then `ifs-fail … NUKEM2.CMP`; NUKEM2.CMP cut again at exactly 1,597,208 bytes |
| duke3d | `d7433cd0` | the 5.8 MB COPY fails as before |
| descent2, doom, heretic, quake, shadowwarrior | stopped | pre-fault screens only |

**Write fault, cause** (lead, 06:45): the only notification of the lazy-commit
supervisor came from the VM's own PIT tick on the VM's thread, which is the
thread waiting in `dosvm_disk_write_ready`; the capacity wait therefore never
drained on a real image (the host harness polled externally). The fix makes the
capacity loop notify the supervisor and wait up to the write budget.

**Bio Menace capture under load** (`12-sound-setup-3.hmp.txt`): the 16 bytes at
2b92:0049 are an ISR prologue, `50 53 51 52 06 1E 56 57 55 BD 43 3A 8E DD 8B EC`
(push ax, bx, cx, dx, es, ds, si, di, bp; mov bp,3A43h; mov ds,bp; mov bp,sp):
DS 3A43h is the ISR's own data segment. DS:D3B8h read 0000 and DS:D24Eh FFFF
three times, 2 s apart, after the game had started. The hang is intermittent
under load (hung in `df8dfdf1`, started in `e6b94535` alone and in `bad32bdb`
with five guests).

**Font** (fx-cp437): the detection screen's check marks and De-ICE's input
marker now render as CP437 glyphs.

## Per-title status (image 89c2f278…, before fx-wgate and fx-dosc-commit)

| Title | Status | Files | Steps verified | Notes |
| --- | --- | --- | --- | --- |
| duke2 | blocked (defect) | 0 | 3 | copy to C: fails on DN2SW10.SHR (solo run) |
| blakestone | blocked (defect) | 0 | 3 | copy to C: fails on BSSW30.SHR |
| descent | blocked (defect) | 0 | 5 | drive, `GAME\DESCENT`, Create, Install menu checked; unarchiver write fails |
| descent2 | blocked (defect) | 0 | 5 | as descent; README.TXT write fails |
| hexen | blocked (defect) | 0 | 0 | lead batch: CALCOPY fails on DM.EXE; step file reworked, not rerun |
| doom | not reached | 0 | 0 | lead batch stopped at De-ICE "Create it?" (no `y`); reworked, not rerun |
| hocus, raptor, rott, shadowwarrior, duke3d | not reached | 0 | 0 | lead batch hit the read-only source (SFX rename); reworked with the C: copy, not rerun (the copy would hit the defect) |
| wacky, terminal | not reached | 0 | 0 | lead batch lost to the runner prune (serial.log removed); reworked with the C: copy, not rerun |
| wolf3d, keen4, cosmo, biomenace | not reached | 0 | 0 | lead batch lost to the runner prune or artifact budget; DCL steps from D: written, not rerun |
| heretic, quake, jazz | not reached | 0 | 0 | lead batch lost to the runner prune; reworked, not rerun |

Setup-program screens (DMX SETUP, Build SETUP, HMI SETUP, in-game menus) were
not reached: every title needs the installed tree first. The step files carry
short exploratory key sequences for them, to be replaced after the first run
on the fixed image.
