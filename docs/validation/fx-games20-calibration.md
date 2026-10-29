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
   Commands that write (MD, COPY, batch copies) are separate steps with a quiet
   settle; the large COPY uses a 30 s quiet window (the screen is static while one
   big file is copied).
3. **Descent and Descent II** (Parallax INSTALL.EXE): the directory field
   follows a fixed `C:\` prefix (default `GAMES\DESCENT`, `GAMES\D2DEMO`); typing
   the full target produced `C:\C:\GAME\DESCENT` and `C:\C\GAME\DESCENT2`. The
   steps type `GAME\<DIR>` only; then "Create it?" Yes, "Install …" menu, extraction.
4. **De-ICE (doom, heretic, quake INSTALL.BAT)**: "Which drive to install to?"
   takes one letter without Enter; then the directory field (default from the
   .DAT `PATH=`), then "That directory does not exist! Create it? Press 'Y' …".
   The lead batch stopped at that prompt (no `y`).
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

## Product defect: a slow DOS write revokes the C: write gate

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
