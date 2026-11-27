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
| wolf3d | `71f8a6fd` (re-promoted on `8f398445`, see below) | 12/12 identical + `CONFIG.WL1` | 25/25 | calibrated: every settle passed, orderly close |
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

## Round 6: image 67674443 (capacity-wait kick, fx-dosperf amendment 4, fx-gameport amendment 2), 2026-10-30

Image `67674443c1d087c9265280edf021325a2fe8c4e26187204a51c55cba49c96b3f`; all
titles but the three already calibrated, six guests at a time, from 07:24. New
`[dosvm] lazy-run` records (duration, result, pending before→after).

| Title | Run | Installed tree (compared with the reference) |
| --- | --- | --- |
| duke2 | `2fcb50e9` | 10/10 identical: the first ZIP-SFX title through (the capacity wait drained: `lazy-defer reason=capacity pending=3125` → `lazy-run ms=5634 pending=3089->0`) |
| hocus | `77342052` | 10/10 identical |
| blakestone | `b62573c7` | 18/18 identical + `PLAYTEMP` (game) |
| wacky | `a74d8c42` | 7/7 identical + `WACKY.CFG` |
| doom | `e795113a` | 20/20 identical + `DEFAULT.CFG` (De-ICE route of fx-deice, then SETUP) |
| heretic | `fa59b2fb` | 22/22 identical + `HERETIC.CFG` |
| quake | `1ffb9557` | 16/16 identical, `ID1/PAK0.PAK` included |
| biomenace | `f97edde9` | 14/14 identical + `CONFIG.BM1`; the game started with five other guests |
| cosmo | `d7d48ff4`/later | 5/5 identical + `COSMO1.SVT`; the main menu is still not found |
| descent | `e63d0d2d` | DESCENT.HOG and the other first-volume files byte-identical to the ARJ member (the round-4 corruption is gone); DCNTSHR.EXE, DESCENT.PIG and SETUP.EXE are generated |
| descent2 | `b61878e6` | extraction completes (24 files), then "Error reading descent2.adv", "Installation failed."; D2DEMO.EXE never bound (lead: a 4 KiB read into DS:FC98 crossed FFFFh, fx-d2adv) |
| hexen | `a479c701` | 10/11; HEXEN.WAD: `ifs-fail fn=1109 err=-205` with 17 sectors pending and the VM CPU-bound (lead: the provider invalidated the 64 KiB read-cache block on every sector write, fx-dosperf amendment 5) |
| duke3d, raptor, rott, shadowwarrior, terminal | `c510369b`, `4aec2260`, `9b818df1`, `d2747668`, `9974d31e` | none: the SHR COPY fails; duke3d and raptor show the writer waiting at `pending=3520` until the request fails, then the commit (fx-dosperf amendment 5) |

**Gameplay exploration (fx-acccases) and staging option A.** The first
`explore --gameplay --title wolf3d` stopped before boot on the cut base ("nested
partition bounds", `3483eeca`). With option A (`docs/validation/fx-calibrate-tool.md`,
"Gameplay staging on cut images") two runs (`f09eea0b`, `c7bd00bf`) passed launch,
the VM, `fullscreen_request mode=19`, `fullscreen=1` and the enter step, and the
copy check found the 13 pinned files byte-identical in the journal; both stopped
at the digital-sound check because Wolf3D's menu lost most enter keys
(Read This! page 3; the cursor on Change View). The recipe now holds game keys
0.2 s (`GAME_HOLD`), as the installer calibrations do.

## Round 7: image 90e64163 (fx-dosperf amendment 5, fx-d2adv), 2026-10-30

Image `90e64163bdf7818f4dd44d592f23ca31fa6e825479358f7cad5a6bf9bf666e8a`
(integration 11b, build `c853f977e`). All twenty titles ran from 09:22, six guests
at a time, starting with the eight titles that were still failing.

| Title | Run | Installed tree |
| --- | --- | --- |
| descent2 | `72197ecd`, rerun `ad788ae6` | 25 files with `D2DEMO.EXE` bound; "Installation successful"; the two runs are byte-identical (fx-d2adv fixes "Error reading descent2.adv") |
| descent | `92976646`, rerun `c16d503e` | 17 files, the two runs byte-identical; the 13 members wholly in the first volume (`DESCENT.HOG` and the rest) are byte-identical to the ARJ (7z on the host); `DESCENT.PIG` spans the second volume |
| duke2 | `727d4fff` | 10/10 identical: `NUKEM2.CMP` complete (earlier cut at 1,597,208 bytes) |
| hocus | `e14e31d7` | 10/10 identical |
| wacky | `345c8927` | 7/7 identical + `WACKY.CFG` |
| blakestone | `a48c439d` | 18/18 identical + `PLAYTEMP` |
| doom | `e701b94f` | 20/20 identical + `DEFAULT.CFG` |
| heretic | `332a75a3` | 22/22 identical + `HERETIC.CFG` |
| biomenace | `1faaf202` | 14/14 identical + `CONFIG.BM1`; the start reached "Ready - Press a Key" in 19 s with five other guests (no IRQ0 hang) |
| cosmo | `f393a53d` | 5/5 identical + `COSMO1.SVT`; the first screen appears in about 10 s (before: 5-8 min) |
| keen4, jazz | `b81fbf58`, `e8f82f84` | byte-identical to their pins |
| hexen | `91ffe926` | 10/11; `HEXEN.WAD` missing |
| duke3d, raptor, rott, shadowwarrior, terminal | `5bca5584`, `4169540a`, `1b7d15d3`, `7dd85646`, `772375d0` | none: the copy from D: to `C:\MEDIA` fails |

**Large writes still fail** (hexen and the five ZIP-SFX titles). All of them
fail the same way. One INT 21h write (`[dosvm] ifs-fail fn=1109 err=-205
dos=29`; -205 is `VFS_ETIMEOUT`) runs out the 30 s write budget
(`DOS_FILE_WRITE_BUDGET_US`). It does so after one to three capacity cycles
(`lazy-defer reason=capacity pending=3520`, then `lazy-run ms=5900-6300
pending=~3300->0`). In hexen there are 14 consecutive `[dosvm] perf`
windows with `exits=0` from the first capacity wait to the failure, so the VM
stays inside one call. The faults come after 3.9 MB (sw), 7.2-7.6 MB (duke3d,
terminal), 9 MB (hexen) and 11.1 MB (raptor, rott). Each run also begins with
`lazy-run ms=1001-2001 pending=11->11`, which commits nothing. duke3d logs one
`lazy-run ms=11598 pending=0->0` while `committed_bytes` rises by 3.6 MB.
Lead: fx-dosperf amendment 6 turns the budget into a no-progress deadline.

**Cosmo's main menu** (lead fix `98c90ca7b` in 11b, after this image). Cosmo's
`TitleLoop` (cosmore reconstruction, `src/game1.c`) polls
`IsAnyKeyDown() = !(inportb(0x60) & 0x80)` between frames. Its own INT 9
handler has already read the make code. `dosvm_kbd.c` `kbd_pop()` returned FFh
on an empty queue, but the 8042 keeps its last byte (QEMU `hw/input/ps2.c`
`ps2_read_data`: "if no data left, we return the last keyboard one"). So no
key ever appeared held, and the title fell through to the credits and the demo.

**Step-file rewrites from the captures:**
- Parallax `INSTALL.EXE` and HMI SETUP poll the keyboard, so their keys use
  quiet settles. The first SETUP key waits 12 s, because a 4 s settle stopped
  on the blank installer frame and the next key was lost.
- Auto Detect finds the VM's Sound Blaster 16/AWE32 at 220, IRQ 7, DMA 1, with
  music SB Pro/16 (OPL3) at 388. descent2 `ad788ae6` confirmed the new route,
  19/19.
- The DMX SETUP routes (doom, heretic) were ended by Esc at the IRQ list; a
  later Enter then launched the game. They now accept IRQ and DMA, then "Save
  parameters and launch", then F10 and Y.
- duke2 and blakestone animate and never idle, so they use fixed waits. duke2's
  Q and Y had landed in the attract loop after a 65 s quiet settle.
- hocus and wacky now explore their real SETUP menus.
- cosmo now goes to the Main Menu, then Q and Y (pending the port 60h fix).

**Gameplay (wolf3d).** With 0.2 s holds (`ff89e80b`), and again with timed
waits in the input (`c3b1d35b`, `docs/validation/fx-calibrate-tool.md`
"Timed waits"), the fullscreen game ended on Change View: one `up` of five
registered. In the windowed installer calibration, `up` x4 with the same hold
reached Sound. A diagnosis run with a screendump after every key follows.

**Promotions on this image** (reviewer Lead):
- biomenace `1faaf202`: compare-installed PASS, 14 same, `CONFIG.BM1` config.
- descent2 `ad788ae6`: pin basis "installer-reproduced: runs 72197ecd,
  ad788ae6; archive segmented SOW not host-extractable". The two runs gave
  byte-identical 25-file trees, and the installer showed its own "Installation
  successful" screen. `compare-installed` cannot build a reference for a
  segmented SOW title (`segmented_sow_not_extractable`, by design), so the pin
  is the comparison basis. Replays are checked against it by
  `dos_games.compare_pinned`, with `DESCENT.CFG` (written by SETUP) as config.
- descent `c16d503e`: pin basis "installer-reproduced: runs 92976646,
  c16d503e; archive segmented SOW not host-extractable". Both runs gave the
  same 17-file tree, byte for byte, and the installer showed its "Installation
  successful" screen. In addition, the 13 members that lie wholly in the
  first volume (`DESCENT.HOG` among them) are byte-identical to the ARJ
  member (7z on the host); `DESCENT.PIG` continues into the second volume.
  `DESCENT.CFG` (written by SETUP) is config. `compare-installed`:
  `segmented_sow_not_extractable`; `compare_pinned` against the pin: PASS.
- doom `06a1bbde`: compare-installed PASS, 20 same, `DEFAULT.CFG` config
  (rewritten by DOOM on quit). The DMX SETUP route is Keyboard only, then Sound
  Blaster music 220, Sound Blaster FX 220, IRQ 7, DMA 1, 3 voices, "Save
  parameters and launch DOOM", F10 and Y.
- hocus `7c2b760a`: compare-installed PASS, 10 same, `HOCUS.SAV` config
  (written by SETUP on "Save Settings & Exit"). SETUP sets Music Card Sound
  Blaster, Sound FX Card Sound Blaster, Four voices, 16-bit mixing.
- heretic `9886fc7e`: compare-installed PASS, 22 same, `HERETIC.CFG` config;
  the same DMX route. The game quits through its main menu ("quit game"),
  since F10 on the title page does nothing.
- duke2 `c353a7be`: compare-installed PASS, 10 same; `NUKEM2.-GT` and
  `NUKEM2.-NM` are config. Both are written by the game, not by INSTALL.
  `NUKEM2.-GT` (36 bytes) holds the key bindings and options: scan codes
  48h, 50h, 4Bh, 4Dh (arrows), 1Dh (Ctrl) and 38h (Alt), then flags.
  `NUKEM2.-NM` (144 bytes, all zero) looks like the empty saved-game name
  table. The set depends on how the game ended: runs `89f8db35` and
  `008960b5`, which never quit, left `NUKEM2.-ST` instead. The comparison
  policy takes exact names only (`dos_game_extract.compare_installed`: "Exact
  names, never wildcard/extension exemptions"), so the policy names the two
  files of the calibrated route, which quits through Quit Game and Y.
  `NUKEM2.-*` would need a schema change.
- blakestone `985845e0`: compare-installed PASS, 18 same, `CONFIG.BS1` config
  (written on "Quit to DOS"). Route: MAIN OPTIONS, Game Options, Sound (effects,
  digitized sound and music on AdLib/Sound Blaster), Esc x3 and Y.
- cosmo `2c8c27f0` (image `af6a3cec…`, with the port 60h fix): compare-installed
  PASS, 5 same, `COSMO1.CFG` config (written on quit). Enter at the Forbidden
  Planet title opens the MAIN MENU, then Q and Y. The menu's wait spinner
  animates, so those two steps use fixed 10 s waits.

## Round 8: images af6a3cec, b4221412 (integration 11b) and 3a7c03d8 (Beta), 2026-10-30

**af6a3cec** (fx-dosperf amendment 6, the no-progress write deadline). All six
large-file copies ended in `ifs-fail fn=1109 err=-28 dos=39` (ENOSPC). The
journal had grown well past the size of the file being written:

| title | journal at ENOSPC | file size |
| --- | --- | --- |
| shadowwarrior | 22.0 MB | 13.2 MB |
| hexen | 27.1 MB | 10.6 MB |
| duke3d | 43.3 MB | 5.8 MB |
| rott | 76.0 MB | 3.6 MB |
| terminal | 76.1 MB | 3.7 MB |
| raptor | 119.3 MB | 1.9 MB |

Raptor's close reported `cleanup result=-30 data_loss=1`. The fix was fx-dosperf
amendments 7 and 8.

On the same image the port 60h fix opened Cosmo's main menu, and Cosmo was
promoted (above).

Quake: `dos-fail fn=3d00 name=c:/game/quake/id1/pak0.pak dos=1 origin=1`, with
`fn=4400 dos=31` before it, both from protected mode. That is fx-quakeopen:
the DPMI 0300h caller frame on the host's real-mode stack in UMA.

**b4221412** (fx-gameport amendment 4). Wacky Wheels' SETUP still reports
"Unknown Music error code" for both the SoundBlaster and AdLib music devices.
Only `[vm-audio] attach` and `play_dma` (the FX choice) appear; no OPL record.
This is parked until fx-wackyopl.

**3a7c03d8** (Beta merge with fx-dosperf amendment 8). The large-file titles
install with journal growth of about 2x the data and no write failures:

| title | run | COPY | tree |
| --- | --- | --- | --- |
| raptor | `ce3c677d` | 30 s | 7/7 + `SETUP.INI` |
| duke3d | `85589bbf` | 62 s | 17/17 + `DUKE3D.CFG` |
| hexen | `0193aa56` | 114 s (CALCOPY) | 11/11 + `HEXEN.CFG` |
| rott | `4c6dfe42` | 43 s | 17/18 + `BATTLE.ROT`, `CONFIG.ROT`, `SCORES.ROT`, `SOUND.ROT`; `VENDOR.DOC` changed |

ROTT's `VENDOR.DOC` is the game's own behaviour, not storage. The installed
file is 8,120 bytes and carries the older Apogee number 214-271-2137; the SHR's
copy is 7,752 bytes with 972-271-1765. `CheckVendor()` (`rt_cfg.c`; rottexpr,
https://github.com/LTCHIPS/rottexpr) compares the CRC of `VENDOR.DOC` with the
WAD's `VENDOR` lump and rewrites the file from the lump when they differ.
`HUNTBGIN.WAD` holds the old text. SNDSETUP runs ROTT's own SOUND SETUP, which
calls it. Lead decision 2026-10-30: `VENDOR.DOC` is config for ROTT, alongside
`SOUND.ROT`, `CONFIG.ROT`, `SCORES.ROT` and `BATTLE.ROT`.

The SETUP routes of the four titles select Sound Blaster next. Hexen's DMX
SETUP asks for Keyboard only, then SB music 220, SB FX 220, IRQ 7, then Save
and launch; the game quits through its menu. Raptor's Cygnus SETUP takes the
defaults. Duke3D's and ROTT's card lists are explored first.

**Promoted on 3a7c03d8** (reviewer Lead; the Beta line becomes main, and acc-t23
revalidates every title on the final image):
- raptor `75d1e71d`: compare-installed PASS, 7 same, `SETUP.INI` config.
  Route: Keyboard, Sound Blaster music 220, Sound Blaster FX 220, IRQ 7, DMA 1,
  four digital channels, Save Settings.
- hexen `a244c627`: compare-installed PASS, 11 same (`HEXEN.WAD` included),
  `HEXEN.CFG` config (written by SETUP: `snd_sfxdevice 3`, `snd_musicdevice 3`,
  `snd_sbport 544`, `snd_sbirq 7`, `snd_sbdma 1`). DMX route: Keyboard only,
  then Sound Blaster music 220, Sound Blaster FX 220, IRQ 7, DMA 1, 6 voices,
  then Esc, "Quitting to DOS. Save settings?", Yes.

Standing rule (lead 2026-10-30): a title may be promoted without asking when
its run has every step verified, an orderly close, and an installed tree that
is identical except for config files the game writes itself, with the reason
recorded here. The lead is told afterwards.

- terminal `4da102c0` (standing rule): compare-installed PASS, 36 same. Two config
  files, both written by setup programs:
  - `SETUP.CFG`: TV SETUP writes it on "Save Settings before exiting? Yes".
  - `SOUNDRV.COM`: DIGPAK's SETD copies the chosen driver `SB16.COM` and patches
    its IRQ field. The file differs from `SB16.COM` in two bytes, at offsets
    264-265: FFFFh in `SB16.COM`, 0007h in `SOUNDRV.COM`.

  Route:
  - DIGPAK auto-detect lists its drivers with Gravis UltraSound first; this is
    its fixed list order.
  - Five down selects SoundBlaster 16, and the status line reads "SoundBlaster
    or compatible detected at base address: 220 IRQ: 7".
  - The driver test plays (`[vm-audio] play_dma=1 hz=11000`).
  - The setup reports "Sound Driver successfully configured as SOUNDRV.COM".

  `SETUP.CFG` records `FXDevice = 0` and `MusicDevice = 0`. Correction: TV
  does not use the Apogee Sound System enum. Its sound goes through DIGPAK
  (`SOUNDRV.COM`), and its music is mixed in software into the same digital
  stream (see "Terminal Velocity audio" below).
- duke3d `e6ce5c49` (standing rule): compare-installed PASS, 17 same,
  `DUKE3D.CFG` config, written by SETUP on "Save Settings before exiting?
  Yes" (`FXDevice = 0` and `MusicDevice = 0`, SoundBlaster in the enum
  above; `BlasterAddress = 0x220`, `BlasterInterrupt = 7`, `BlasterDma8 = 1`,
  `NumVoices = 8`, `MixRate = 11000`). Route:
  - Sound Setup; FX card Sound Blaster (two below None).
  - Sound Blaster Configuration: Use These Settings (0x220, SB16/AWE32, IRQ 7,
    DMA 1/5).
  - 8 voices, 8-bit mixing, stereo, 11 kHz.
  - Music card Sound Blaster (two below None).
  - Esc, Esc, Yes.

  SETUP's start step settles on 8 s of quiet: at 4 s, run `f83780b3`
  captured it still loading.
- shadowwarrior `bdc437d0` (standing rule, Beta image bfb587cd, measured
  871 s): compare-installed PASS, 13 same, `SW.CFG` config, written by SETUP on
  "Save Settings before exiting? Yes" (`FXDevice = 0` and `MusicDevice = 0`,
  SoundBlaster; `BlasterAddress = 0x220`, `BlasterInterrupt = 7`,
  `BlasterDma8 = 1`, `NumVoices = 8`, `NumBits = 8`, `NumChannels = 2`,
  `MixRate = 11000`). The route uses the same 3D Realms SETUP as duke3d.
  - Sound Setup; FX card Sound Blaster (two below None).
  - Sound Blaster Configuration: Use These Settings (0x220, SB16/AWE32,
    IRQ 7, DMA 1/5).
  - 8 voices, 8-bit mixing, stereo, 11 kHz.
  - Music card Sound Blaster (two below None).
  - Esc, Esc, Enter on Yes. Y does nothing on that dialog: run `d36df49a`
    left SETUP open on it.

  The 314-354 s installer step now completes without focus loss: fx-lowdisk
  is in bfb587cd, and no low-disk notice took focus (`d36df49a`, `e8d184bd`,
  `bdc437d0`). SETUP needs about 17 s to load, and an 8 s quiet settle caught
  the DOS/4GW banner (`e8d184bd`). Its start step is therefore a fixed 30 s
  wait, after which the Main Menu stays unchanged.
- quake `2bfa9e97` (standing rule, Beta image bfb587cd, measured 894 s):
  compare-installed PASS, 16 same, `ID1/CONFIG.CFG` config. QUAKE writes its
  key bindings and settings there when it quits. fx-quakeopen is in bfb587cd,
  so the protected-mode open no longer fails.
  - De-ICE installs in 512-535 s.
  - "Prepare to enter Quake!" Enter starts QUAKE, which reports SB DMA 5 and
    11025 Hz (from BLASTER; QUAKE has no setup program) and plays demo1.
  - Esc opens the MAIN menu; Down x4 reaches Quit; Enter shows a quit
    confirmation (QUAKE picks one of several messages); Y returns to DOS with
    the shareware order screen.

  The menu cursor spins and the demo plays, so no quiet settle ever came (120 s
  each, `aaf72828`); the menu steps use fixed waits. At 40 s QUAKE was still
  loading demo1 and took the Esc late (`383eb4c6`), so the start step waits
  75 s.

**acc-install timeouts** (lead 2026-10-30, security contract
`test_owner_security_items_in_acc_t23`):
- A promoted run records `measured_seconds` in its calibration. This is the
  session from the runner's start to the end of its last step: each step starts
  at its first stimulus and lasts its `elapsed` (`dos_calibrate.measured_seconds`).
- `write-cases` sets the replay's timeout to
  `min(7200, max(2400, ceil(1.5 * measured_seconds)))` and copies the value
  into `dos_install`. Today every promoted run is 377-721 s, so every timeout
  is 2,400 s.
- The 15 earlier promotions took the value from their promoted run's
  `run.json`; for wolf3d, keen4 and jazz that file is the copy kept after round 4.
- The contract test accepts up to 7,200 s for `acc-install-*` only, and
  checks the formula and the total against the real per-case bounds.
  `acc-dos-*` and LAN cases stay at most 2,400 s.

**Gameplay: Wolfenstein 3-D promoted on 3a7c03d8** (reviewer Lead; the lead
extended the standing rule to gameplay on 2026-10-30).

Earlier runs (`ff89e80b`, `c3b1d35b`, `df0a1a68`) and their causes:
- `c63a425b`, a diagnosis with a screendump after each key, showed every key
  reaches the fullscreen game; the earlier key-loss reading was wrong. The
  menu opens on New Game because Wolf3D's `ReadConfig` sets
  `MainItems.curpos=0` whenever `CONFIG.WL1` exists, and the staged pin
  contains it. The route was corrected accordingly.
- The digital-sound step could not pass before fx-audioevid. `[vm-audio]`
  attach and play records were printed only on `CBI_F_VERBOSE` boots.

Runs `7b9a714f` and `bada9ea1`:
- Every acceptance step passes: VM, fullscreen mode 13h, enter (timed waits,
  then New Game, episode, skill), digital
  `[vm-audio] vm=1 play_dma=1 hz=7042 units=3605`, OPL
  `opl_writes=422 key_writes=1`, gameplay checkpoint, play, quit (F10, Y),
  `returned early=0`, `cleanup data_loss=0`, desktop.
- The 13 pinned files are byte-identical in the sealed desktop C: journal.

Region and promotion:
- Checkpoint region `[18,328,246,64]` is the status bar's FLOOR / SCORE /
  LIVES block (1 / 0 / 3).
- The 3D view depends on timing (the guard, the shot). BJ's face animates.
  AMMO depends on how many shots the held fire key gives. All three are left
  out.
- The region's pixels are identical in both runs.
- `promote --gameplay` recorded run `bada9ea1` with region hash `fbf1f92f…`.
  `acc-dos-wolf3d` is now runnable on that image.

**DOOM and Heretic gameplay** (standing gameplay rule, Beta image
bfb587cd). Both routes go from the title through Esc, New Game, episode and
skill, with timed waits: `w20, esc, w5, ret, w5, ret, w5, ret, w10`. Play is
`up, ctrl`; quit is `f10, w2, y`. The per-key screendumps of the explorations
show every screen of the route: DOOM `6352aad2` and Heretic `87fd835c`, both
on 3a7c03d8, with the same keys. DOOM's first pair run (`2d20e7b1`) stopped
at the skill menu: the step file had lost the third Return, which is now
restored.

Pair runs on bfb587cd: DOOM `7e8b077f` and `c2a96332`, Heretic `af1d7243` and
`4dd2a522`.
- Every acceptance step passes: VM, fullscreen mode 13h, enter, digital
  `play_dma=1 hz=11025 units=256`, OPL (DOOM `opl_writes=440 key_writes=15`,
  Heretic `opl_writes=377 key_writes=9`), checkpoint, play, quit (F10, Y),
  `returned early=0`, `cleanup data_loss=0`, desktop.
- The journal tree check is unchanged in all four runs: DOOM 21 files,
  Heretic 23, no rewritten config, no added file, sealed.

Regions (the checkpoint is taken at the first in-game frame, before the play
keys):
- DOOM `[0,336,284,64]`: the status bar's AMMO 50, HEALTH 100% and ARMS
  block. The face animates and the 3D view depends on timing, so both are
  left out.
- Heretic `[110,322,414,54]`: LIFE 100, the wand ammo 50, the key slots, the
  empty inventory box and ARMOR 0. The life chain and its gem slide, the
  gargoyles at both ends animate, and the 3D view depends on timing, so all
  are left out.
- The region pixels are identical in both runs of each pair (DOOM
  `9fa02bf0…`, Heretic `8dd2ff15…`).

`promote --gameplay` (reviewer Lead, standing rule) recorded DOOM `c2a96332`
and Heretic `4dd2a522` on bfb587cd. `write-cases` makes `acc-dos-doom` and
`acc-dos-heretic` runnable on that image.

**Blake Stone gameplay** (standing gameplay rule, Beta image bfb587cd).
Route, checked on the per-key screendumps of `96856580` (enter, same keys)
and `a19a7da2` (whole route):
- Enter: after 20 s, eight Enters pass the Apogee, JAM and PC-13 screens and
  the title; Main Options New Mission; mission 1 Star Institute; difficulty
  level 2; the mission 1 briefing; "Get Ready, Blake!".
- Then Enter dismisses "You must find the RED access card … Press a key". One
  Ctrl fires the auto charge pistol, which gives the digitized sound before
  the `digital` check, as the Wolf3D route does. In `8b730e0f` the route
  stopped at "Press a key", so no digitized sound played before the check.
- Play: `up, ctrl`.
- Quit: Esc opens Main Options. Esc again asks "Quit to DOS? Are you sure (Y
  or N)?". Y shows the shareware screen "Goldfire must be stopped!", Enter
  shows "You'll never succeed Stone! … Take the challenge", and Enter returns
  to DOS. Runs `96856580` and `f0db9a96`/`e7776937` stopped on those screens.

Pair runs `47085e31` and `f3d56ce1`:
- Every acceptance step passes: VM, fullscreen mode 13h, enter, digital
  `play_dma=1 hz=7042 units=4096`, OPL `opl_writes=410 key_writes=1`,
  checkpoint, play, quit, `returned early=0`, `cleanup data_loss=0`, desktop.
- The journal tree check: 19 files, no added file, sealed. `CONFIG.BS1` is
  reported as `rewritten_config`: Blake Stone writes its configuration when it
  quits, the same config class as QUAKE's `ID1/CONFIG.CFG` (lead 2026-10-30).

The region `[0,0,640,28]` is the top bar: FLOOR: 1, STAR INSTITUTE GENERAL
OPERATIONS, LIVES: 3. Several areas depend on timing, so they are left out:
- the 3D view;
- the heartbeat monitor;
- the weapon charge bar;
- the message panel, which changes with events.

The region's pixels are identical in both runs (`2af31ec7…`, also in
`f0db9a96`/`e7776937`). `promote --gameplay` recorded run `f3d56ce1`, and
`acc-dos-blakestone` is runnable on bfb587cd.

**Wolfenstein 3-D install re-promoted: one arrow per step** (lead
2026-10-30).

What failed: `acc-install-wolf3d` failed in the acc-t23 run `77a390a5` on
bfb587cd, with a host load average of about 9. In `sound-setup-10`
(`down x7` in one action, Sound to Quit), only one Down registered, so the
cursor stopped on Control:
- Enter opened Control, and Y did nothing there.
- The installed-return text then walked into the menus.
- Nothing caught the slip at the step that slipped, because those steps have
  no expectation.

Wolf3D's menu polls the key-state table and ignores keys while the cursor
slides, so a press and release that falls inside the slide is lost when the
VM runs slowly.

The fix: the step file now sends one arrow per step:
- up x4 to Sound;
- down x7 to Quit (Control, Load Game, Change View, Read This!, View Scores,
  Back to Demo, Quit; Save Game is greyed and skipped).

Each step holds the key 0.2 s and settles quiet with `changed=true`: the
screen must change, then stay still for 3 s, within 60 s. A lost key leaves
the screen unchanged, so that step ends unmatched and the replay fails at the
step that slipped. A text expectation cannot be used, because these menus are
in graphics mode.

Exploration `8f398445` (bfb587cd):
- 34/34 steps, 0 unmatched.
- Each capture shows the cursor on the named item.
- The quit confirmation is one of Wolf3D's random messages ("Dost thou wish
  to leave with such hasty abandon?").
- The installed tree is byte-identical to the earlier pins.

The `71f8a6fd` calibration was reset to needs-lead-calibration and
re-promoted on `8f398445` (reviewer Lead, measured 380 s, timeout 2,400 s).
compare-installed PASS: 12 same, `CONFIG.WL1` config.

The wolf3d gameplay route already sends one key per action with timed waits
of 5-12 s, so it is unchanged.

**Audit of the other promoted install routes** (lead 2026-10-30, after the
acc-t23 run on bfb587cd). Every promoted step file was searched for an action
with more than one menu key. Seven titles had repeated arrows in one action:
- biomenace and keen4: down x3, in the game's own menu;
- duke3d and shadowwarrior: down x2, twice, in 3D Realms SETUP;
- hocus: up x5 twice and down x2, in its SETUP;
- jazz: down x4 and down x2, in its SETUP;
- terminal: down x5, in the DIGPAK driver list.

These now go through `Steps.arrows` in the step-file generator: one key per
step, held 0.2 s, then a quiet settle with `changed=true` (3 s still, 60 s
timeout). The step names note the position, e.g. "Down 2/2: Sound Blaster
highlighted". wacky's draft also has repeated arrows, but it is still
parked.

The other multi-key actions left are the Backspace runs that clear text-mode
path fields; those go through the BIOS key buffer.

Each title was explored again on bfb587cd, under the usual four parallel
explorations. Every capture was checked, and every exploration had 0
unmatched settles and a tree byte-identical to the earlier pins. Each
calibration was then reset and promoted again (reviewer Lead):

| Title | Run | Measured | compare-installed |
| --- | --- | --- | --- |
| keen4 | `0082e099` | 389 s | PASS, 7 same + `CONFIG.CK4` |
| biomenace | `d7540e23` | 526 s | PASS, 14 same + `CONFIG.BM1` |
| hocus | `7b49bf3a` | 403 s | PASS, 10 same + `HOCUS.SAV` |
| duke3d | `6754e1e9` | 555 s | PASS, 17 same + `DUKE3D.CFG` |
| jazz | `b420d551` | 365 s | PASS, 77 same + `MDRV004D.MUS` |
| terminal | `f85c7ff7` | 465 s | PASS, 36 same + `SETUP.CFG`, `SOUNDRV.COM` |
| shadowwarrior | `0fb3aec4` | 804 s | PASS, 13 same + `SW.CFG` |

These replace `e6ce5c49` (duke3d) and `bdc437d0` (shadowwarrior). All
acc-install timeouts stay at 2,400 s.

Blake Stone's install route (acc-t23 `5d6ee39d`) already used one key per
step. It slipped because the JAM intro logo was still on screen 120 s after
`BS_AOG.EXE`, so every later key landed one screen early. Those intro screens
run on the game's timer. Two changes follow:
- The start step now waits a fixed 300 s. The menu steps settle within 60 s
  instead of 120 s, which keeps the session inside its 7,200 s budget.
- In `11fceddb` the shareware screens after Y ("Goldfire must be stopped!",
  "You'll never succeed Stone!") waited more than 300 s for a key or their
  timer. The quit is now Y, Enter, Enter, as in the gameplay quit. An Enter
  that reaches the DOS prompt only prints a new prompt.

Exploration `51c96655` (bfb587cd) passed with 30/30 steps and 0 unmatched:
- At 300 s the title is on screen, and Enter opens MAIN OPTIONS.
- Down, Down reach Game Options; Sound and the sound settings follow.
- Esc x3 brings up the quit prompt, then Y and the two shareware screens,
  and Enter returns to DOS.

It was re-promoted (reviewer Lead, measured 843 s, timeout 2,400 s);
compare-installed PASS, 18 same + `CONFIG.BS1`. `CONFIG.BS1` differs from
the earlier pin in one byte (offset 742: 0x4f where the old pin had 0x4b).
This is state the game writes into its own config, so the tree was re-pinned
(`pin-installed`).

**Gameplay titles parked on kernel defects** (Beta image 343a6682, lead
decision 2026-10-30). The lead is opening directives for these. Each line
gives the evidence run and its records:

- keen4 (OPL music): runs `b2c2b47c` and `cb99e57e`.
  - Fullscreen and the world map are reached, and the AdLib initialisation
    burst is seen (`perf_port 0388 exits=11190`).
  - After it there is no `opl_writes` record and no further OPL write. On
    bfb587cd, `a98962e8` had logged `opl_writes=418` and later bursts.
  - The VM is software-interrupt bound (`perf_cost cause=rm_int` about
    30,500 exits, about 0.76 s, per 2 s window). IRQ0 is delivered at about
    80/s, against the 560 Hz the id sound code programs for AdLib.
- duke3d (sound IRQ): run `7821e95f`.
  - Fullscreen 13h, `play_dma=1 hz=11000` and `opl_writes=262` are all
    reached.
  - Then `[dpmi] fail fn=000b bx=0` and `fn=0001 bx=024f`, with
    `irq_wait irq=7 isr=0080`, first at depth 2 inside INT 10h AH=0Eh, then
    at depth 0 for the rest of the run. The cadence shows `merged=1273
    if_clear=19160`.
- terminal (keys at Select Mission): run `1ffafeeb`.
  - The window, fullscreen, menu music (`menu-digital`, `menu-music-1/2`)
    and begin all pass.
  - "Select Mission" then ignores every key (five Enters, Up, Ctrl, Esc, Y)
    while the VM runs in protected mode (`perf_cost cause=switch` about 5,200
    exits per window). There is no `irq_wait`.
  - TV also logs `[dpmi] memory … reported=0176b000 largest=0161f000`: 0500h
    reports more than 0501h then grants.
- raptor (keys at dialogs): runs `884974dd`, `5b699897`, `b8bec067`,
  `4966250c`, `357ad01e` and `e0f4d5e7` (bfb587cd), and `a59b7246`
  (343a6682).
  - Enter at Choose Difficulty, NAVCOM and "Abort Mission?" is taken in some
    runs and ignored in others. Wake keys only help part of the time.
- jazz (gameplay): run `739f5e99`. After fx-dpmi16, `JAZZ.EXE` stops the VM:
  `lifecycle stage=stop reason=2 vector=13 eip=000f104c`, with no `[dpmi]`
  record.
- shadowwarrior (gameplay): run `f6cf25f5`, under host load from acc-t23 and
  four explorations.
  - `ifs-fail fn=1108 err=-205 name=SW.GRP dos=30` produces "Read fault
    error reading drive C, Retry, Ignore, Fail?" at "Loading sound and
    graphics".
  - The lead's rule: a DOS read must never fail into INT 24h because the host
    or the VM is slow.
  - The quiet rerun `71d79b43` (no other exploration, only acc-t23) fails
    the same way, so this is not load noise. The read before it held 923 ms
    for `chain_steps=7242`. The failing 4-byte read of SW.GRP (26,056,769
    bytes) held 2,002 ms for `chain_steps=12144 cache_hits=7241`, then
    `err=-205`.
  - Each seek-and-read walks the FAT chain from the first cluster, so the
    cost grows with the file offset until the walk crosses the 2 s hold
    limit.
- rott (install, SNDSETUP): run `f874c4e0`, the same class as duke3d.
  - The effects test plays (`play_dma=1 hz=11000 units=256`). Then come
    `[dpmi] fail fn=000b bx=0` and `fn=0001 bx=0247`.
  - After that, `irq_wait irq=7 isr=0080 depth=0` repeats 50 times, and the
    screen after "8 bit mixing" never comes (steps 32-35 unmatched).

**Image f3fbac42** (fx-dosvm-beta1, the always-on MIDI record, fx-chainwalk
1-3).

Fixed on this image:
- Keen 4's OPL music (`3659805c`: `opl_writes=418`, every step passes).
- Terminal Velocity's keys (`a85f5d12`: every kbd event delivered, no drops).
- Shadow Warrior's SW.GRP read fault. The read completes slowly
  (`vfs_hold ms=1476 chain_steps=14698`), with no -205 and no INT 24h.

The new `[dpmi] exception` and `exit_in_irq` records show what the sound IRQ
hang of the three Apogee Sound System programs is. Each one page-faults on a
write in its IRQ7 handler's prologue (`89 55 f4 89 55 ec`, stores at
EBP-0Ch/-14h), on the host's interrupt stack at ESP f02007xx:

| Run | Program | Fault | ESP |
| --- | --- | --- | --- |
| `d2fd39d3` | duke3d gameplay | `n=0e error=6 eip=0027aee8` | f0200760 |
| `a0cd4f68` | shadowwarrior gameplay | `n=0e error=6 eip=002ec89d` | f0200760 |
| `347f1900` | rott install (SNDSETUP) | `n=0e error=6 eip=0025e2d3` | f0200768 |

After the fault the client's error path runs: 000Bh and 0001h fail with
`selector:null` and `selector:dos`. Then
`exit_in_irq … irq=7 … exceptions=1` follows, and IRQ7 stays in service.
The lead opened fx-irqstack; the three titles stay parked on it.

**Keen 4 gameplay promoted on f3fbac42** (standing rule, reviewer Lead).
- Route: start `w45, ret, w3` dismisses "Ready - Press a Key". Enter:
  `w6, ret, w6, esc, w4, ret, w4, ret, w12` goes through the intro, the title,
  Main Menu New Game and the difficulty to the Shadowlands world map.
- Play: `up, ctrl`. Quit: Esc, Esc and Y ("Really quit?").
- Pair `3659805c` / `dbaca7a0`, every step passes: fullscreen 0Dh, OPL
  `opl_writes=418 key_writes=1`, quit, `data_loss=0`. The tree: 8 files,
  unchanged.
- The region `[16,8,162,64]` is the scorebox (score, lives, ammo), identical
  in both runs (`e98e5c1a…`). The world map and Keen's sprite are left out.
- Recorded: `dbaca7a0`.

Other titles on f3fbac42. Every keyboard byte now reaches the guest: the
`[dosvm] kbd` records show no drops, no flushes, and every IRQ1 taken. Keys are
still lost intermittently in games that poll a key-state table once per frame.
When the VM does not run during the 0.2 s host hold, a key's make and break
queue together, and the guest reads them back to back. Example, Raptor's Y in
`be88e53e`:

    [dosvm] kbd … events=2 queued=2 in60=2 … data=95 …

The game then never sees the key down. The lead opened fx-keyhold: a minimum
guest-time hold between a consumed make and its break. These titles are parked
on it:

- raptor:
  - `99eccce2` and `be88e53e` reach flight. The routes are mapped: name and
    callsign, difficulty, hangar Fly Mission, NAVCOM, flight.
  - "Abort Mission?" took Y in `99eccce2` and ignored it in `be88e53e`, 4 s
    after the dialog appeared in both runs.
  - Earlier runs ignored Enter at Choose Difficulty or NAVCOM unless an arrow
    came first. This is the same intermittent key loss.
- cosmo:
  - `887f7268` and `bd901fb4` pass. The first in-game Q was ignored in
    `a74a54df`, `2d73fb28`, `42e63926` and `5cd0c548`.
  - In `bd901fb4` and `2d73fb28` the gameplay checkpoint captured QEMU's
    "Guest has not initialized the display (yet)" frame (640x480, region hash
    `41dd2846…`), not the HUD (`87c46fc6…`), while Cosmo ran in mode 0Dh
    fullscreen.
  - The per-key dumps also show all-black frames between normal ones.
  - The checkpoint is not stable until the presenter's VGA state is
    explained, so Cosmo is not promoted.
- terminal:
  - `a85f5d12`, `c88a8f5e`, `26c9c0fe` and `f486f8ff` map the route: Select
    Mission, difficulty, name, call sign, Stage 1-1, story, about five
    briefing pages, then Esc to launch. After about 40 s of launch comes
    flight, with the HUD at sect/dist, wepn PAC and ammo inf.
  - The quit is Esc, "Return to Menu (Y/N)", Y, then Main Menu (Play Game,
    Options, Instructions, Scores/Credits, Ordering Info, Quit).
  - The Esc that starts the launch was ignored in `f486f8ff`.

Descent II (`880309cd`): the record is now ungated, but `midi.age` stayed 0.
The guest writes MPU data (0330/0331 pairs) without ever sending 3Fh, and the
VM dropped those bytes outside UART mode. Fixed on wt/fx-mpuack, which
forwards data bytes like the SB16 and DOSBox do. Next image.

**Wacky Wheels install promoted on 343a6682** (standing rule, reviewer Lead).
fx-dpmiconf removed the DPMI 0601h refusal behind SETUP's "Unknown Music error
code" (`451c839d`, bfb587cd). On 343a6682 there is no `[dpmi]` record besides
the usual 0a00h and 0506h.

Two route changes:
- In `da19819f` the 4 s quiet settle on SETUP's start ended on the DOS/4GW
  banner, so the Down was lost and Enter opened Controls. The start is now a
  fixed 30 s wait.
- Enter on SoundBlaster as music device now goes straight back to MUSIC/FX
  CONFIG (`7552fb14`). The route then presses Esc to reach the setup menu and
  Esc again to leave SETUP.

The full route:
- Sound fx device: SoundBlaster (Up 1/5 to 5/5), four voices, eight-bit
  mixing.
- Music device: SoundBlaster (Up 1/6 to 6/6 from Leave menu).
- Then Esc, Esc.

Exploration `f9f9dd9c`: 41/41 steps verified, 0 unmatched, measured 457 s
(timeout 2,400 s). compare-installed PASS: 7 same + `WACKY.CFG` (written by
SETUP).

**Beta image 847d5a3b (beta-img4): ROTT install promoted, gameplay rebound.**

fx-irqstack (an ESPFIX bug in the 16-bit stack return) removes the IRQ7
handler page fault. ROTT's SNDSETUP run `695dc33b` has no `[dpmi]`
exception and no `irq_wait`, and goes through the whole SOUND SETUP:
- Setup Sound FX: Sound Blaster, Use Current Settings, 4 voices, mono,
  8-bit mixing.
- Setup Music: Sound Blaster. Enter returns to SOUND SETUP; Enter on Setup
  Music reopens the list with Sound Blaster as the current choice; Esc goes
  back.
- Esc brings up "Do you wish to save your changes?", and Y gives "Sound setup
  complete. Type ROTT to run the game."

The four former exploration steps now carry these observed screens. Prose is
not part of the steps identity.

The run has 36/36 steps verified and 0 unmatched, measured 583 s (timeout
2,400 s). It was promoted (reviewer Lead) and the tree pinned:
compare-installed PASS, 17 same + `BATTLE.ROT`, `CONFIG.ROT`, `SCORES.ROT`,
`SOUND.ROT` and `VENDOR.DOC` as config (the lead's CheckVendor decision
above). All 20 installs are now promoted.

Gameplay rebinding: each promoted gameplay case is bound to its calibration
image. So every promoted title was replayed on 847d5a3b with its unchanged
step file. Each replay passed every step, with the same `steps_identity` and
the same region hash, so each title was rebound: the calibration was reset
and promoted again on the replay run.

| Title | Run | Region hash |
| --- | --- | --- |
| doom | `cb22ca33` | `9fa02bf0…` |
| heretic | `ca238f99` | `8dd2ff15…` |
| blakestone | `be4cc341` | `2af31ec7…` |
| hexen | `bc727e60` | `b89eda36…` |
| biomenace | `a03040a1` | `7af18418…` |
| quake | `e203ea8c` | `ba80b1f4…` |
| descent | `ebc3da4f` | `df831705…` |
| keen4 | `d6a2b9b1` | `e98e5c1a…` |

Wolf3D's replay `c9707f7c` failed its `digital` step: no `play_dma` before the
120 s deadline, while OPL played (`opl_writes=422`).
- The per-key dumps of `cac01b3d` show the cause. 12 s after the skill choice
  the screen was still black ("Get Psyched" and the level load), so the route's
  last `ctrl` fired into the load and no shot played. The level then showed
  ammo 8, unfired.
- The enter route now waits 30 s before the shot. That changes the steps
  identity, so Wolf3D was promoted again rather than rebound.
- Runs `e807310e` and `a4c54958` (847d5a3b) pass every step, digital
  `play_dma=1 hz=7042 units=3605`, with the region `[18,328,246,64]` identical
  in both and equal to the earlier hash `fbf1f92f…`. Recorded: `a4c54958`.
- A third run (`197628a3`) was lost to a runner EAGAIN at 10:15, which also
  hit two other runs (`08bc7a99`, `0f840261`). The cause is a transient
  EAGAIN on the QMP socket; the fix is fx-qmpeagain.

**Duke Nukem 3D gameplay promoted on 847d5a3b** (standing rule, reviewer
Lead). fx-irqstack removed the IRQ7 handler fault.

Route:
- Enter: `w25, ret, w5, ret, w5, ret` goes through the 3D Realms logo and the
  title. Then the attract demo loads (about 90 s), and its main menu appears
  over it.
- `w90, ret, w5, ret, w5, ret` selects New Game, the episode and the skill,
  then `w90` covers the E1L1 load (rooftop).
- Play: `up, ctrl`.
- Quit: Esc opens the menu; Up wraps to Quit Game; Enter shows "Are you sure
  you want to quit? (Y/N)"; Y; then two shareware screens, each closed with
  Enter.

Pair `0e0d0b98` / `543c37ed`:
- Every step passes: fullscreen 13h, digital `play_dma=1 hz=11000`, OPL
  `opl_writes=262 key_writes=4`, quit, `data_loss=0`.
- The tree: 18 files; `DUKE3D.CFG` is rewritten on quit (config).
- The region `[32,352,416,46]` (HEALTH 100, ARMOR 0 and the weapons panel)
  is identical in both runs (`4ee9c12c…`). The 3D view and the ammo are left
  out. Recorded: `543c37ed`.

Another run, `5dd86ddd`, left the level after a debug trap in Duke's own code:

    [dpmi] exception vm=1 client=1 n=01 … cs=01f7 eip=0027624c … depth=0 irq=-1 … code=595b8bc0c38d

Duke's error exit followed (000Bh, 0001h). The VMM's debug exits (`db=`) and
CLI learning were active, so this looks like a host single-step leaking to the
client as #DB. It was reported to the lead. The case keeps the defect visible:
an acc-t23 run that hits it fails.

**Shadow Warrior gameplay** (847d5a3b). fx-irqstack removed the fault, and SW
now plays: Enter The Wang, then a skill, then the level.
- Its quit needs one more Enter, on the TEN ad screen.
- The pair `ca6455cb` / `dd98f83b` passes every step, but the region hashes
  differ (`3fa57632…`, `2f97c63b…`). An enemy hits the player before the
  checkpoint, and the whole palette, HUD included, carries a red damage tint
  that depends on timing (health 069 against 092).
- The in-game menu restores the normal palette and pauses the game. The route
  therefore ends `enter` with Esc, so the checkpoint is taken under the menu,
  with the region kept on the weapons panel `[184,340,190,38]` (health is left
  out). `play` starts with Esc to resume.
- This route is recorded in the step file and runs on the next image.

**Terminal Velocity** (847d5a3b, keys delivered). Runs `3adab425` and
`4deea5f4` map the whole route:
- The briefing pages lead to the launch: Esc launches at the end of the
  briefing, and an extra Esc's "Return to Menu?" is closed with N.
- Flight follows.
- Quit:
  - Esc opens "Return to Menu (Y/N)"; Y returns to the Main Menu about 20-40 s
    later.
  - Down x5 reaches Quit; Enter opens "Quit Game" with No/Yes and No
    highlighted (Y does nothing there).
  - Down, then Enter, quits.
- The final route is recorded and runs on the next image.

**Beta image ee36794b (beta-img5, build ad1c9de0d).** This image adds
fx-modex, fx-tfleak, fx-copyrace round 3, w32write, the 120 ms key hold,
egablank, mpudiag, dpmi21, irqstack, cdslash and mpuack.

Rebinding (each run passes every step, with the promoted `steps_identity`
and region hash unchanged; reviewer Lead):

| Title | Run | Region hash |
| --- | --- | --- |
| doom | `6ad4208a` | `9fa02bf0…` |
| heretic | `858b5656` | `8dd2ff15…` |
| blakestone | `2d6269b9` | `2af31ec7…` |
| hexen | `fce8287f` | `b89eda36…` |
| keen4 | `b0e3a444` | `e98e5c1a…` |
| descent | `fa1a100b` | `df831705…` |
| quake | `ce52890d` | `ba80b1f4…` |
| biomenace | `991990aa` | `7af18418…` |
| wolf3d | `48fb6010` | `fbf1f92f…` |
| duke3d | `36e55de8` | `4ee9c12c…` |

Duke3D: a second run, `25ece0bf`, is also clean. With fx-tfleak there is no
`[dpmi] exception n=01` in either run. `cadence_clock` reports `tf_loose`
rising to about 2,480 with `tf_claimed=0` throughout.

Host faults (this workstation's RAM flips bits under load; lead
2026-10-31). Each was rerun once after evicting the image's page cache
(`posix_fadvise DONTNEED`):
- `342cb232` (biomenace) and `76a2bde5` (wolf3d): every guest step passed,
  then the host tree check reported "UNIFIED.SHA does not match base bytes".
  - Re-reading `C:\SYSTEM\DOS\UNIFIED.IMG` from each overlay gave
    `a55b979a…` once and the canonical `a4e3a592…` once, in a different read
    order for each run.
  - Four later reads were all canonical, chunk by chunk.
  - So a cached page of the image was flipped while it stayed resident.
- `a4f8d4cb` (quake): `[dosvm] create refused stage=disk error=-5 …
  step=base-sidecar`. The guest read the same flipped base.
- `17d4edfd` (jazz): `JAZZ.EXE` returned at once after nine RTM loader
  exceptions; the rerun `53daf74a` ran the game. Isolated, rerun passed.

New gameplay promotions on ee36794b (standing rule, reviewer Lead):
- **Cosmo**:
  - With the 120 ms hold, both in-game Q presses are taken.
  - fx-egablank: no placeholder frames.
  - Pair `ccd22b74` / `3e5120fd`: OPL `opl_writes=649`, HUD region
    `[0,306,640,86]` identical (`87c46fc6…`). Recorded `3e5120fd`.
- **Terminal Velocity**:
  - Route:
    - begin: the briefing pages, Esc x4 (one launches), N.
    - quit: Esc, Y; after 40 s the Main Menu; Down x5 to Quit; Enter; Down
      to Yes; Enter.
  - Pair `168411a0` / `262d61f9`: menu-digital and menu music, digital
    `play_dma=1 hz=11025`. Region `[204,6,140,44]` (weapon PAC and ammo inf)
    identical (`a58838b5…`). `VOX.INI` added. Recorded `262d61f9`.
- **Rise of the Triad**:
  - Enter goes through the Apogee logo and the title, then NEW GAME,
    Taradino Cassatt, and difficulty "I'm in my element: lead". A 60 s wait
    covers "The Hunt Begins" and the level load.
  - Quit: Esc, Up to QUIT, Enter, then Y on the trap-door dialog, and Enter
    on the order screen.
  - Pair `0e6b1302` / `d93330b3`: digital `hz=11000`, OPL
    `opl_writes=99`. Region `[0,2,172,26]` (the score digits) identical
    (`474699d0…`). The level timer and the 3D view are left out. Recorded
    `d93330b3`.
- **Duke Nukem II**:
  - Route: the existing enter route, then the first level ("Welcome to Duke
    Nukem II!").
  - Quit: Q, Y, then Enter on the high scores, Q and Y at the main menu.
  - Pair `6f9336ce` / `a0723457`: fullscreen 13h (fx-fsframe holds),
    digital `hz=5000`, OPL `opl_writes=662`. Region `[16,338,512,58]` (score,
    weapon and health bar) identical (`9ec13e28…`). `NUKEM2.-GT` rewritten
    and `NUKEM2.-V1` added (save and state files). Recorded `a0723457`.
  - A third run, `bcf627bc`, never launched the game. See the desktop
    launcher note below.
- **Hocus Pocus**: fx-hocusvga and fx-modex give a correct picture.
  - Enter: the Apogee logo, the main menu, Begin a new game, Time Tripping,
    Moderate, then level 1 with the "Collect all of the Magic Crystals" hint.
  - Quit:
    - Esc opens the game menu; Q selects "Quit to Main Menu"; Enter; Y at
      "Quit game?".
    - After 10 s, Q selects "Quit - return to DOS"; Enter; Y.
    - A Q pressed during the 6 s transition was lost in `dffad6d4`, so the
      route now waits 10 s.
  - Pair `d61c9a00` / `6719d1be`: digital `play_dma=5 hz=10000`, OPL
    `opl_writes=1332`. Region `[104,100,420,118]` (the hint dialog, static
    until the first key) identical (`1d5092e5…`). Recorded `6719d1be`.
- **Shadow Warrior**:
  - fx-irqstack removed the IRQ7 fault.
  - The in-game menu freezes the damage tint rather than resetting it: pair
    `bc135c8f` / `07c6a65e` had health 075/070 and differing hashes. The
    route therefore opens the menu (Esc) 38 s after the skill choice, before
    the first enemy hit, so health is 100 and there is no tint.
  - `play` resumes with Esc. Quit: Esc, Up to Quit, Enter, Y, then Enter on
    the two shareware screens.
  - Pair `7c142910` / `ec056be3`: digital `hz=11000`, OPL `opl_writes=208`,
    `SW.CFG` rewritten. Region `[184,340,190,38]` (weapons panel)
    identical (`06d7ad97…`, also in diagnosis `61ee82ca`). Recorded
    `ec056be3`.

Still parked or in progress:
- **Jazz Jackrabbit**: fx-dpmi21 and fx-modex together give a correct
  picture.
  - Route: GAMEPLAY OPTIONS needs Up to DONE and Enter; Esc skips the intro
    to the main menu; then New Game, difficulty and episode.
  - "Loading Diamondus Level One" takes more than 40 s, then "Now
    approaching Diamondus" and the level (`53daf74a`).
  - Parked on an intermittent start failure: in three of seven runs
    (`17d4edfd`, `a99e03ba`, `78cd2fa9`) Borland RTM loads segments on demand
    through nine `[dpmi] exception n=0b` (segment not present). After the
    ninth, on selector 026C at 00B7:362A (`les bx,[bp-0Ah]`), `JAZZ.EXE`
    returns before any key and without a `[dpmi] fail` record. The passing
    runs went on through more such faults.
- **Wacky Wheels gameplay**: mapped up to the race-type list (Bronze, Silver
  or Gold Wheels Race), after the vehicle and engine class. Its key-state
  menus make the route long; not calibrated yet.
- **Raptor**: parked (keyboard path, int9=0). **Descent II**: parked
  (fx-mpurec).

Desktop launcher, two runs (`bcf627bc` duke2, `0f667006` hocus, both on
ee36794b):
- The Start-menu launch keys (Ctrl+Esc, P, G, Enter, T, Enter) left the menu
  on Programs > StartUp (Empty), so the game was never launched.
- In both runs the first-launch image verification shows `pauses=833` (one
  per block) and `ms≈85,000`. Passing runs show about 110-126 pauses and
  57-61 s.
- The desktop input path looks starved or misrouted while the verifier
  pauses for pending input. Both reruns passed.

The installed-tree pins of all 19 then-pinned titles match file by file (size
and SHA-256, no missing or extra file) in both caches: dos-cal's and the copy
in beta-img4's `build/downloads/dos-titles`. The f3fbac42 acceptance failures
on `DESCENT.CFG` and `CONFIG.BS1` came from an older cache.

Bio Menace's quit (fx-biomquit) and the Hexen/TV/Duke3D first-frame window
(fx-dosreveal) are fixed on 343a6682: Bio Menace `5c8a7080` and Hexen
`ef689dc4` pass every step.

**Hexen and Bio Menace gameplay promoted on 343a6682** (standing gameplay
rule, reviewer Lead).

Hexen:
- Route: start `w120, ret, w3`. The window opens only after G20RUN's copy;
  the Enter dismisses the "4 Level Demo Version, Press any key" banner.
- Enter: `w45, esc, w4, ret, w4, ret, w4, ret, w12` goes through the title,
  the main menu, New Game, Fighter and the skill.
- Play: `up, ctrl`. Quit: `f10, w2, y` ("are you sure you want to quit?").
- The Esc came 8 s after the switch to graphics in the earlier route, inside
  the loading bar, and aborted Hexen. 45 s fixes it.
- Pair `67ef244d` / `42cbe3ef`, every step passes: fullscreen (mode 12h
  first), digital `play_dma=1 hz=11025`, OPL `opl_writes=281`, quit,
  `data_loss=0`.
- The tree: 12 files, `HEXEN.CFG` rewritten on quit (config), sealed.
- The region `[72,322,496,54]` (LIFE, mana, inventory arch, A.C.; the life
  chain and its gem are left out) is identical: `b89eda36…`.
- Recorded: `42cbe3ef`.

Bio Menace:
- Route: start `w120, ret, w3` dismisses "Ready - Press a Key".
- Enter: `w60, ret, w8, ret, w5, ret, w5, ret, w15` goes through the intro,
  the technical-help screen, the title, Main Menu New Game, then Begin Normal
  Game.
- Quit: Esc opens the Main Menu, Esc again asks "Really quit?", and Y quits.
- Pair `c7574a0c` / `86bb7de8`, every step passes: fullscreen mode 0Dh, OPL
  `opl_writes=483`, quit, `data_loss=0`.
- The tree: 15 files, unchanged, sealed.
- The region `[4,10,216,60]` (the score, ammo, lives, grenades and keys
  panel) is identical: `7af18418…`.
- Recorded: `86bb7de8`.

**Quake gameplay and its music** (lead 2026-10-30).

Quake plays its music from red-book CD tracks. The shareware QUAKE101 package
carries no CD tracks: the VM's CD-audio service reports `cdaudio … result=no_tracks`.
So this edition has no music to check. The catalog now records:
- `"music": "cd-audio"` and coverage music `cd-audio`, with a `music_note`
  that gives the reason;
- `dos_games` accepts `cd-audio` only together with a `music_note`, and adds
  no music check for it;
- the SB16 digital effects check stays required.

Red-book CD audio itself will be verified with a title that ships audio
tracks.

The gameplay route:
- Enter: `w45, esc, w4, ret, w4, ret, w15` goes from demo1 through Esc, Single
  Player and New Game to the start map.
- Play: `up, ctrl`.
- Quit: through the console, `grave_accent, w2, q, u, i, t, ret`.

Pair `2756f1af` / `27d0fa4a` (343a6682):
- Every step passes: fullscreen 13h, digital `play_dma=5 hz=11025
  units=2048` (16-bit DMA 5), checkpoint, play, quit, `returned early=0`,
  `cleanup data_loss=0`, desktop.
- The tree: 17 files, unchanged, sealed.

The region `[272,350,368,50]` (health 100, the shells icon and ammo 25) is
identical in both runs (`ba80b1f4…`). The face animates and the 3D view
depends on timing, so both are left out. Recorded: `27d0fa4a`.

**Descent gameplay promoted on 343a6682** (standing gameplay rule, reviewer
Lead). fx-dpmiconf fixes the "Error locking midi callback function" stop.

Route:
- The first launch loads data for about 100 s, then asks for a pilot name
  (keys typed during the load are lost).
- Enter: `w100, w20, a, c, e, ret` creates pilot "ace". Then `w8, ret`
  selects Keyboard Only, `w10, ret` New Game, `w8, ret` Rookie, and
  `w12, esc` skips the briefing; `w20`.
- Quit: Esc opens "Abort game? YES/NO" with YES highlighted, where Y does
  nothing, so Enter on YES. Then Up wraps to Quit in the main menu, Enter
  shows the "Register Descent!" screen, and Enter returns to DOS.

Pair `06cfe983` / `e2966e8c`:
- Every step passes: fullscreen 13h, digital `play_dma=1 hz=11025`, OPL,
  quit, `data_loss=0`.
- The tree: 17 files. `DESCENT.CFG` is rewritten (config), and `ACE.PLR` is
  added: the pilot file Descent creates for a new pilot, a runtime file like
  TV's `VOX.INI`.

The region `[392,300,128,86]` is the secondary-weapon panel (CONCSN MISSILE
006), identical in both runs (`df831705…`). The 3D view, the shield icon and
the energy gauges are left out. Recorded: `e2966e8c`.

**Descent II: General MIDI by hand** (lead decision 2026-10-30, option a). The
earlier install route accepted Auto Detect's music card, SB Pro/16 PAS 16
(OPL3) at 388, so `DESCENT.CFG` had `MidiDeviceID=0xa009`, `MidiPort=0x388`,
and the catalog's `general-midi` music could not be checked
(`43199598`: OPL only).

HMI SETUP's Select Music Card list (probe on 343a6682) is: None, Sound
Blaster FM (OPL2), SB Pro/16 PAS 16 (OPL3) (highlighted, the current
choice), Sound Blaster AWE32, General MIDI, Gravis Ultrasound. The list wraps
around. The install route now:
- presses Up to reach Change Music Card, then Enter;
- presses Down twice, one key per step, to reach General MIDI, then Enter;
- in Select Port, presses Enter on 330 (default);
- leaves Setup Information showing "Music: General MIDI, Port: 330".

Exploration `60e3ced0` passed with 25/25 steps and 0 unmatched. It was
re-promoted (reviewer Lead, measured 470 s). `DESCENT.CFG` now has
`MidiDeviceID=0xa001`, `MidiPort=0x330` and was re-pinned. Every other file
matches the earlier installer-reproduced pins (`72197ecd`, `ad788ae6`).

Gameplay `a5e4052c` with General MIDI:
- Digital and OPL pass.
- The game writes to the MPU-401: `perf_port port=0330` about 30-57 exits per
  window, each paired with a status read on 0331.
- No `midi_bytes`/`note_ons` record appears. In `dosvm_sb16.c` that record
  sits after `else if (!verbose) return;`, so normal boots never print it.
  This is the same evidence-gating class that fx-audioevid fixed for the
  attach, `play_dma` and `opl_writes` records. Descent II gameplay waits for
  that record.

**Gameplay `start` phase** (lead 2026-10-30). The Hexen demo, Keen 4 and Bio
Menace wait in text mode for a key before graphics:
- Hexen demo: DOS/4GW, then "Hexen: Beyond Heretic, 4 Level Demo Version, Press any key to continue."
- Keen 4 and Bio Menace: the detection screen's "Ready - Press a Key".

The recipe sent input only after the switch to graphics, so the first
explorations (`ac17ae76` for Hexen, `64fd8171` for Keen 4) waited 900 s at
`graphics`. Launch arguments such as id's `NOWAIT` would change how the
original binary runs, and G20RUN.BAT cannot send keys. The optional `start`
phase (`docs/validation/fx-calibrate-tool.md`) sends these keys between `vm`
and `graphics`.

**Terminal Velocity audio** (lead 2026-10-30). In gameplay run `8dd4a83e`
(3a7c03d8) the game reached flight and digital sound played
(`play_dma=1 hz=11025 units=1378`), but there was not a single OPL write in
menus or flight. TV's music is mixed in software into the digital stream:
- `GAME.EXE` contains "Music Freq : %d", "Music Volume : %d%%", "Music : On/Off"
  and "Low on memory. Turning off music.".
- The installed tree has only DIGPAK drivers (`SB16.COM`, `SBPRO.COM`, …) and
  the GUS `ULTRAMID`; there is no FM or MIDPAK driver.
- TV's SETUP has no music-device step.

The catalog entry is changed from `"audio": "both", "music": "opl"` (coverage
music `opl`, `general-midi`) to `"audio": "digital", "music": "digital"`
(coverage music `digital`).

The music must be proven separately from the effects. The optional gameplay
`begin` phase makes this possible:
- `enter` stops at the main menu.
- `menu-digital` waits for the first `play_dma`.
- `menu-music-1` and `menu-music-2` each wait for a cadence record
  (`[vm-audio] vm=N cadence blocks=…`, one per ~2 s window) with at least
  20 DMA blocks. This is a continuing transfer at the menu before any action,
  not a one-off effect: TV's menu showed 40 blocks per window.
- `begin` then enters the game.
- Titles without `begin` keep their case. The phase applies to the
  single-player case only (`dos_games.menu_music_steps`).

`VOX.INI` is written by TV on its first in-game run, as a runtime
configuration. The gameplay tree check accepts it as an added file next to
the pins (`verify_copied` `added`). It cannot be in the install comparison's
`config`, because `compare_installed` requires config files to exist in the
installed tree.

**Commander Keen 4 audio** (lead 2026-10-30). Gameplay run `932c9811`
(bfb587cd) reached the world map (start, mode 0Dh fullscreen and enter
passed), then failed its `digital` step: no `play_dma` in the whole run, only
`opl_writes=418`. The Galaxy engine of Keen 4-6 has AdLib FM and PC speaker
sound only: its sound effects use the OPL chip even on a Sound Blaster, and no
digitized sound exists in these games
(<https://www.vogons.org/viewtopic.php?p=1433706>). The Sound Blaster-specific
soundtrack was dropped during development in favour of AdLib only
(<https://keenwiki.shikadi.net/wiki/Keen_6_Development>). The catalog entry
changes from `"audio": "both"` to `"audio": "opl"` (music stays `opl`), as
already for biomenace and cosmo, which use the same engine family;
`write-cases` drops the `digital` step from `acc-dos-keen4`.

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
