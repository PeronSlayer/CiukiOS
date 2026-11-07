# fx-acc28: three img27c acceptance failures

Written 2026-11-07. Evidence: the img27c acceptance run (`acc-t23`, image
`81eb286a…`, build `6d76aedfe6f8`). Host evidence and commands are in
`build/codex/fx-acc28.md`. The QEMU items to rerun are listed at the end.

## 1. `acc-install-shadowwarrior` (installed tree differs from the pin)

Run `fe98d68f`. The pin and recipe are not stale, and the DOS file path did
not fail. The system volume ran out of space.

Evidence:
- Serial log: `[dosvm] ifs-fail fn=1113 err=-28 name=SW.GRP dos=39`, meaning
  ENOSPC, DOS error 39 "disk full". It follows `lazy-defer reason=capacity`
  records at `committed_bytes=81895936`.
- The step 9 screen shows the DOS Box notice "Drive C: is full (256 MiB
  limit or disk space)". The installer stops after a truncated `SW.GRP`, so
  `CREDITS.TXT` and `SWHELP.EXE` are never written.
- A FAT census of the stopped overlay, read through the qcow2 L1/L2 tables
  over the image, finds 1 free cluster (4,096 bytes) on C:.
- The canonical img27 image had 29,223 free clusters (119,697,408 bytes)
  when it was built. The 2026-10-29 main image had 34,797 (142,528,512
  bytes).

Growth of the system volume during the run, from a file-by-file diff of the
overlay against the image:

| File | Bytes |
| --- | ---: |
| `PROFILE\Settings\DOS\G0K2….COW` (desktop C: journal) | 85,959,680 |
| `/System/PAGEFILE.SWP` | 16,777,216 |
| `/System/MEDIA/SW/*` (staged by the runner) | 13,384,000 |
| `/System/LOGS/BOOT.LOG` and the rest | ~0.97 MB |
| **Total** | 117,085,513 |

The recipe writes two things through DOS: the media copy to `C:\MEDIA\SW`
(13.4 MB) and the installation (about 31.5 MB). The managed C: journal stores
one 1 KiB record for each 512-byte sector. The lead accepted this 2.01x
overhead in fx-dosperf amendment 1 and deferred packed records
(`unified-dos-contract.md`). So about 45 MB of DOS writes needs about 90 MB of
journal. Including the pagefile and the staged media, the case needs about
121 MB, and the image provides 119.7 MB.

This is not a regression of fx-acc26's FAT C2 batching or of fx-bc-cp's
lookup cache. At failure the journal holds 81.9 MB for about 41 MB of
payload, which is the expected 2x. Both tests of whether the install hit the
2x limit (the outer FAT and the journal size) agree.

Decision: no code change. Any fix needs a decision from the lead or the
owner:
1. Packed journal records: a format change to the deferred design.
2. Run `INSTALL.EXE` from `D:` without the `C:\MEDIA` copy. This saves
   about 27 MB of journal, but the recipe must be recalibrated.
3. Stage the media on the optical drive instead of `/System/MEDIA`.
4. A free-space budget for the canonical image.

### Follow-up: running `INSTALL.EXE` from `D:` (lead request, 2026-11-07)

The lead asked for a draft recipe that runs `INSTALL.EXE` from the media
drive without the `C:\MEDIA` copy, as a Windows 98 user would install from a
CD. The draft was not written, because the installer cannot run from a
read-only source:

- Shadow Warrior's installer renames `$sourcedir$\SWSW12.SHR` to `.EXE`, runs
  the self-extractor, and renames it back (`fx-games20-playbook-B.md`, lines
  46 and 64).
- Calibration on image `bfb587cd` recorded the failure from `D:`: "File not
  found on the install disk" (`tests/dos-titles/calibrate/shadowwarrior.json`,
  steps `original-installer-1..3`).
- In the DOS session, `D:` is a read-only view of the host system volume and
  `E:` is a read-only view of the CD. A rename there returns DOS error 5
  (`dos_file_vm.c`, `dos_unified_ifs.c`). Neither view has a copy-on-write
  layer. The same source rename appears in the playbook for Raptor, Duke
  Nukem II, Hocus Pocus and Wacky Wheels.

Space accounting against the 119.7 MB free on img27:

| Route | DOS writes | C: journal | Staged on host C: | Need with pagefile and logs |
| --- | ---: | ---: | ---: | ---: |
| Current: copy to `C:\MEDIA`, media in `/System/MEDIA` | 13.4 + 29.7 MB | ~86.5 MB | 13.4 MB | ~121 MB (fails) |
| No copy, install from `D:` (requested) | 29.7 MB | ~59.6 MB | 13.4 MB | ~94 MB, but the installer fails |
| Copy kept, media staged on the CD (`E:`) | 13.4 + 29.7 MB | ~86.5 MB | 0 | ~108 MB (about 12 MB margin) |

The only saving the installer allows is the staged media on the host volume:
13.4 MB, if the runner stages the archive on a generated CD. The runner
already attaches xorriso optical fixtures as `ciuki-optical`. The `C:` copy
stays.

### Decision: installer media on a generated CD (lead, 2026-11-07)

The lead chose the CD route for every title whose playbook installer renames
its archive in the source directory and whose recipe copied from
`D:\SYSTEM\MEDIA`: Shadow Warrior, Raptor, Duke Nukem II, Hocus Pocus and
Wacky Wheels. The journal format is unchanged.

Runner:
- `install20.json` sets `media` to `E:\<DIR>` for those five titles.
- All four phases return to `needs-lead-calibration`, with no calibration
  block, because `dos_calibrate.py promote` promotes a title's phases from a
  single run (`test_dos_game_extract.py`). The step files change one action, to
  `COPY E:\<DIR>\*.* C:\MEDIA\<DIR>`, with `"verified": false`.
- `acc-t23.json` was regenerated with `dos_games.py write-cases`. Only those
  five cases change, and they become pending until the lead recalibrates.
- `dos_games.stage_install_media` builds `install-media.iso` in the run
  directory from the pinned members and `OWNREG.BAT`. It is level-1 ISO 9660
  (8.3 names, no Rock Ridge or Joliet) and is read back with
  `xorriso -extract`. Nothing is written to `/SYSTEM/MEDIA`.
- Installer cases and explorations whose plan stages on the CD carry
  `devices.optical: "install-media"`.
  `acceptance.qemu_args` attaches that file as `ciuki-optical` on the
  secondary master.

Kernel:
- E: was only the first removable drive. `fx-calstage.md` recorded that a
  native ISO volume is an fs_ro volume without `VFS_DRIVE_REMOVABLE`, so a
  DOS session could not see the CD at all. Windows 98 DOS sessions read
  CD-ROMs through IFSMgr and protected-mode CDFS (Resource Kit ch. 28, as
  cited there). `dos_file_vm.c` `dos_e_drive` now maps the first mounted CD
  as E: when no removable medium is present. The view is read-only like every
  host view.
- The first host run of an ISO E: found two defects:
  - `dos_identity.c` `gate_retain` accepted an opened handle only on a FAT
    volume, so every open on E: returned DOS error 5. It now also accepts the
    drive's current fs_ro mount.
  - `dos_unified_ifs.c` reused a live DTA search when directory, pattern and
    PSP matched. An fs_ro directory always has FAT directory 0, so a second
    `*.*` search in another CD directory resumed the first one (only
    `README.TXT` listed). The search identity now includes `ro` and
    `ro_directory`, as the legacy `dos_file.c` already did.
- Regression: `tests/host/security/dos_identity_test.c` attaches a level-1
  ISO as E:. It opens and reads a file, lists the root and then a
  subdirectory, and checks that create, mkdir and delete are refused with
  DOS error 5. Its `CD view` record is required by `test_dos_identity.py`.
  `tests/host/test_install_media_cd.py` covers the plans, the drafts, the ISO
  stager, the QEMU drive and the kernel wiring.

Expected need for Shadow Warrior with the copy kept and no
`/System/MEDIA`: about 108 MB of the 119.7 MB free on img27, about 12 MB of
margin. The other four titles are smaller.

A related product gap is recorded here but not changed. INT 21h free space
on the managed C: reports the inner FAT (36.7 MB free at the end of this
run), not the outer space the journal can still take. An installer that
checks free space is therefore not refused cleanly before it starts.

## 2. `beta-download-denied` (no `save-error errno=13|30`)

Run `ded9c16b`. The serial log shows `[owner] system volume C: unprovisioned
volume=000008001234abcd; unmanaged until the first account batch`, then
`[netsurf] download event=saved bytes=1024` for
`/System/Services/beta-denied.txt`.

fx-acc27 made `spawn_process` attach OWNER. On a ready image, attach finds
neither a SID nor a store. Only the sealed ACCOUNT service performs the first
account batch (OWNER RESERVE), and that batch is what opens the store and
binds the policy. A probe boot never starts ACCOUNT. The kernel contract
(`user-security-kernel.md`, sec-k03 interim rule) leaves an unprovisioned
fixed volume administrator-writable. The interim credential is uid 1000 with
groups 544 and 545, so it is an administrator. The refusal therefore cannot
happen by contract.

In a normal boot of the same run (`63c4c491`), the account service promotes
the seed (`[owner] store open … fresh=1`, then `policy bound`) before LOGON.
User-security contract 3.6 says: "CONSUMED sets seed_consumed before any
session starts". The same gap affects every probe that issues the interim
desktop credential: the browser, Win32 fixtures, installers, play, restart,
crash isolation, the f3 DOS window probes and the app gate.

Fix:
- `owner_system_provisioning()` (`fs/owner_system.c`) returns true in two
  cases:
  - the volume is UNPROVISIONED;
  - this boot's RESERVE created the store, and ACCOUNT's `bootstrap.state`
    does not yet read CONSUMED with `seed_consumed`.

  It reads the record through a private kernel table, allocated on the heap
  because a `vfs_table` is too large for a 4 KiB frame.
- `supervisor_probe_system_volume()` (`proc/supervisor.c`) runs only in test
  boots. It works in three steps:
  - it starts the sealed ACCOUNT service if that service is not running;
  - it waits, for at most 90 s (entropy included), until the batch is
    consumed and every ACCOUNT thread has been blocked for three samples
    50 ms apart;
  - it logs `[supervisor] system volume provisioning state= result= ms=`.

  Without the sealed image it is a no-op (the k01 interim rule).
- Every desktop-spawning probe calls it after its write gate and before the
  ledgers it compares. The installer-title and f3 window probes take their
  baselines again after the call. `spawn_process` makes the same call before
  issuing a desktop credential in test boots.
- The interim credential then carries the committed CiukiUser profile. That
  is the existing sec-own path in `security_bootstrap_desktop`.
- The volume policy now applies in probe boots:
  - `/System/Services` is SEALED, so a mutation by uid 1000 is refused with
    EACCES;
  - `/Documents` is SHARED, so the second save in the case succeeds.

## 3. `acc-dos-extenders` (no `dosbox: program returned … early=0`)

Run `403679d2`. fx-acc27's CR0 emulation works: `[dosproof] … GWPROOF
result=pass` and `… PMWPROOF result=pass` appear in the serial log, and the
final screen shows the `C:\DPROOF>` prompt. After that, the VM only idles in
INT 28h. The DOS Box needs both `CIUKI_DOSVM_PROGRAM_RETURNED` and
`SHELL_READY`, and both need `exec_pending == 0`.

The production VM code on libx86emu reproduces this with the real fork,
FreeCOM and the acceptance fixtures. Running the same batch under an armed
launch leaves `exec_pending=1`, holding the shell's record
`109b:0752 ss:sp=109b:0709`. GWPROOF alone retires its record; PMWPROOF
alone does not.

Cause: PMODE/W 1.33 (`src/pmodewe.asm`, <https://github.com/amindlost/pmodew>)
saves the original INT 22h terminate address and installs its own handler:
`mov eax,dword ptr es:[0ah]` / `mov _termrmvect,eax`, then
`MOV DWORD PTR ES:[0Ah], pmcode16:_termhandler`. `_termhandler` calls
`_pm_cleanup`, compares CR0, and ends with `jmp dword ptr cs:_termrmvect`.
DOS resumes the parent through the terminated child's PSP terminate address
(INT 22h; RBIL <http://www.ctyme.com/intr/int-22.htm>). FreeDOS `task.c`
`return_user` (<https://github.com/FDOS/kernel/blob/master/kernel/task.c>)
sets `irp->CS:IP` to `ps_isv22` and `irp->FLAGS = 0x200` on the parent's
saved stack, then calls `exec_user`.

The monitor retired an EXEC record only at an IRET to the recorded CS:IP.
With a hooked terminate address, the IRET lands in the handler, and the
parent resumes by a far JMP that does not trap. So the shell's record never
retired.

Decision: an EXEC completes when the IRET restores the caller's recorded
SS:SP. CS:IP is not part of the test (`exec_frame_popped`, used both in the
exit tail and in the lean path's frame refusal). This is safe because the
parent's stack is idle while its child runs, and only the completing IRET
pops the 6-byte INT 21h frame at SS:SP-6. VME observation was already
stack-based (`observe_unwound`).

- `launch_returned` follows from the retired record being the armed launch's
  record and CF being clear.
- `launch_failed` still requires the exact CS:IP and CF set.

This covers every child that installs its own INT 22h handler, not only
PMODE/W. It does not depend on Windows 9x or NTVDM behaviour: it is the DOS
termination path itself.

## QEMU items for the lead

Rerun on the integrated image:
- `acc-dos-extenders`, which needs `[console] dosbox: program returned
  vm=N generation=G early=0` and then `[dosvm] lifecycle stage=cleanup …
  result=0`.
- `beta-download-denied`, which needs `[supervisor] system volume
  provisioning state=2 result=0`, `[owner] system volume C: policy bound`,
  then `[netsurf] download event=save-error errno=13`.
- Every probe-booted case, because each one now provisions the volume first
  and runs under the policy:
  - the other `beta-download-*` and `acc-https-*` cases;
  - `acc-indexed-ddraw-320/-640`;
  - the installers (`acc-installshield5`, `acc-uninstall-*`), play and
    restart observers, and crash isolation.

  For each, check `[supervisor] system volume provisioning … result=0` and
  that the probe ledgers still balance.
- Shadow Warrior, Raptor, Duke Nukem II, Hocus Pocus and Wacky Wheels need
  recalibration: `dos_calibrate.py explore <title>`, then mark the copy step
  verified, then promote. The exploration must show
  `[storage] optical slot=2 drive=D mode=ro … result=0` (a medium), and `COPY E:\<DIR>\*.*`
  completing without "File not found".
