# fx-gap61 G4: DOS-9, CiukiDOS mode

Directive: fx-gap61 (`docs/directives/fx-gap61.md`, in git history) group G4, method
[fx-areas](../directives/fx-areas.md). Research date 2026-11-19. Earlier work on
the same row: [fx-bc-dos](fx-bc-dos.md) (round 5 physical restart, review 1220),
[fx-bc-dos2](fx-bc-dos2.md) (Suggest/Configuration, PIF sections) and
[fx-bc-axq](fx-bc-axq.md) (fork build). All behaviour below is Windows 98's
MS-DOS mode (real-mode MS-DOS after Windows unloads), not a V86 session and not
the Windows NT NTVDM.

## Sources

- Owner's Windows 98 Resource Kit, read in place (`build/rskt/wrkc25_3.htm`,
  "Changing Memory Settings"): Windows 98 ends all running tasks, loads a
  real-mode copy of MS-DOS, runs the program with customized Config.sys and
  Autoexec.bat, and restarts the user interface when the program quits; the
  setting is Program > Advanced > MS-DOS mode. The program runs on the same
  disks as in its window.
- Microsoft MS-DOS Programmer's Reference, device drivers
  ([pcjs copy](https://www.pcjs.org/documents/books/mspl13/msdos/dosref33/)),
  and Ralf Brown's Interrupt List release 61:
  [device driver request header](https://fd.lod.bz/rbil/interrup/dos_kernel/2f0802.html)
  (INIT 0Dh units, 0Eh end address, 12h command line / BPB array, 16h first
  drive number; MEDIA CHECK 0Eh = 01h not changed; BUILD BPB 12h pointer;
  INPUT/OUTPUT 0Eh address, 12h count, 14h start, 1Ah 32-bit start when 14h is
  FFFFh and attribute bit 1 is set; status bit 15 error, bit 8 done, codes 03h
  unknown command, 08h sector not found, 0Ah write fault, 0Bh read fault),
  [List of Lists](https://fd.lod.bz/rbil/interrup/dos_kernel/2152.html)
  (NUL device header at +22h, the device chain REALDOS.COM walks).
- RBIL IBM/MS INT 13 extensions:
  [AH=41h](https://fd.lod.bz/rbil/interrup/io_disk/1341_bx55aa.html),
  [AH=42h](https://fd.lod.bz/rbil/interrup/io_disk/1342.html),
  [AH=43h](https://fd.lod.bz/rbil/interrup/io_disk/1343.html): 16-byte disk
  address packet, at most 7Fh blocks (Phoenix EDD), the block count field
  updated with the blocks moved on an error.
- Upstream FreeDOS kernel (`third_party/freedos/kernel-master`):
  `hdr/device.h` request layout and `struct bpb` (25 standard bytes),
  `kernel/main.c` `init_device` (command line upper-cased plus " \r\n",
  `r_firstunit = nblkdev`, zero units or end address = header unloads the
  driver, `dh_name[0] = nunits`), `kernel/fatfs.c` `media_check` (a new DPB
  is M_CHANGED: BUILD BPB, then `bpb_to_dpb`), `kernel/blockio.c`
  (HUGECOUNT and `r_huge` with ATTR_HUGE). FreeCOM `shell/init.c`: the text
  after `/K` is one command line (`process_input(1, p)`), so the batch file
  receives the drive letter as `%1`.
- Microsoft FAT specification 1.03, as already cited by fx-bc-dos for the
  clean-shutdown gate the loader keeps.

## Per-row table

| Item (what a user does) | Before | After |
| --- | --- | --- |
| Program > Advanced: CiukiDOS mode, warning, current or new CONFIG.SYS/AUTOEXEC.BAT, Configuration... | done (host), fx-bc/dos2 | unchanged |
| Shut Down > Restart in CiukiDOS mode | prompt on this computer's C: only | the user's CiukiDOS drive (DOS Box C:) is a drive of the session; the prompt opens on it with a two-line hint; DOSSTART.BAT first, as before |
| A program kept in a DOS window (typed, profile, Suggest) set to CiukiDOS mode | the window's path was staged as a physical path: `CALL C:\GAMES\...` on the wrong disk, nothing started | `DESK_DOS_MODE_GUEST`: the window's C: maps to the CiukiDOS drive, D: to this computer's C:, E: refused before the restart; a missing drive shows a message and returns |
| Programs > Games title set to CiukiDOS mode | same failure | its own namespace is exported and served the same way |
| Files written in CiukiDOS mode (saves, installs) | not visible in DOS windows | every changed sector is written back into the same journal as one commit before any reader |
| Cancel or failed staging | n/a | the image is dropped unread; staging errors are named (space, fragmentation, removable disk) instead of "Shut down failed" |
| A DOS window used after a cancelled restart, then absorb | n/a | the window's journal wins; the image is kept as `DOSM<n>.OLD` |
| Two restarts before the drive was read | n/a | the export first absorbs the pending session |
| Return: EXIT, program end, WIN | done (host) | unchanged (REALDOS/WIN flush, reset) |
| Foreign PIF CONFIG SYS 4.0 / AUTOEXECBAT 4.0 sections, Suggest wizard | listed as remaining in the DOS-9 notes | closed by fx-bc-dos2 (DOS-3); notes corrected |
| Runtime check | none | kernel self-test `dos.mode`; `dosbox --ciukidos-drive-check` |

## Decisions

1. **A file-level round trip, no fork change.** The unified kernel's own FAT
   code mounts the drive through an ordinary installable block driver; the
   fork, its pins and the V86 path are untouched. The loader is untouched
   (527 bytes free): the native side, which knows the file's clusters, names
   the whole-disk sectors (`vfs_physical_map`, `fat_layout_base`) in an
   8-sector header with a checksum and a nonce, and the CONFIG.SYS line
   carries the header's LBA and nonce. The driver accepts the first BIOS fixed
   disk with EDD packet access whose sector at that LBA carries both.
2. **Letters.** C: stays this computer's disk: CONFIG.SYS (machine drivers,
   `/System/DOS`, CIUKIVIEW views) is read from it, and swapping CDS entries
   would need fork or DOS-internal surgery. The CiukiDOS drive is the next
   letter, known only at run time: REALDOS.COM finds the driver's signature
   (`CIUKDSK`) in the device chain and the drive number the driver kept from
   INIT, and appends `" D:"` to its `/K` command line; AUTOEXEC.BAT sets
   `CIUKIDRV=%1`. The difference from Windows 98 (one C:) is recorded in the
   design text.
3. **Write-back.** The image is compared sector by sector with the merged
   view; only differing sectors are journal writes, committed and sealed
   once. A failure before the commit leaves an uncommitted tail the next open
   discards, and the image stays for a retry. The journal's size and commit
   frontier at export are in the header; a different journal means the
   window wrote after the export, so its data wins and the image is kept.
   A namespace without a journal gets one only when a sector changed.
4. **Where it runs.** Export and absorb are own-store operations
   (`CIUKI_DOSVM_DRIVE_EXPORT`/`ABSORB`, record `ciuki_dosvm_drive_image`)
   under the namespace's removal reservation, as the save operations. The VM
   disk open absorbs without the reservation (creation holds it); the
   own-store readers try it first and leave a namespace in use alone.
5. **Protection of the image's sectors.** The file is read-only, hidden and
   system, so DOS DEL and the native shell leave it alone while a driver
   addresses its sectors directly. Real-mode disk tools that move clusters
   (defragmenters) must not run in CiukiDOS mode with the drive loaded, as
   with any DOS driver that addresses sectors.
6. **Space.** The image is the drive's full size (128 MB for the Base image)
   plus 4 KB. A program kept on the drive needs it; Restart in CiukiDOS mode
   and programs on this computer's C: proceed without it when it cannot be
   written.

## Host evidence

Regressions that fail on the previous code: `dosmode_drive_test.inc`
(persistent saves runner), `ciukidsk_test.c`, the new realmode staging block,
the desktop staging block, dosbox scenarios 61/62 and the self-test case
call interfaces that did not exist, and dosbox scenario 42/44 now require the
GUEST flag the old DOS Box never sent. Commands and results are in the lane
report `build/codex/fx-gap61-dosmode-report.md`.

- Production save manager, VFS and FAT on a partitioned unified-layout base
  (MBR, FAT16 at LBA 63): export, a C model of the driver's run lookup mounting
  the image from the "physical" disk after a reboot, a write in that session,
  absorb (4 sectors), files visible in the namespace; unchanged session;
  pending-before-export; stale journal kept with `.OLD`; discard; title
  namespaces 3 and 4 (no journal created for nothing, one created for a save).
- The assembled CIUKIDSK.SYS under libx86emu with an emulated EDD BIOS on two
  disks: INIT by LBA and nonce on the second disk, 40 runs across header
  sectors, BPB and MEDIA CHECK, reads across seven runs and one long run in
  127-sector calls with 16- and 32-bit starts and an unnormalized address,
  writes across a run boundary, range errors, retry with reset, read and write
  faults, seven refused command lines, a bad checksum and a missing boot
  signature.
- REALDOS.COM under libx86emu: the device chain with and without the driver,
  `" D:"` appended for the English and Italian shells.

## Runtime qualification left to the lead

- `dos.mode` in the self-test boot: payload, disarmed selector, and the first
  whole-disk sector of UNIFIED.IMG read below every cache equal to the file.
- `dosbox --ciukidos-drive-check` as the logged-on user: export and discard of
  that user's drive (record `dosbox: ciukidos drive check ok`).
- A real CiukiDOS-mode round trip on QEMU and on the trial machine (the exact
  records are in the lane report).
