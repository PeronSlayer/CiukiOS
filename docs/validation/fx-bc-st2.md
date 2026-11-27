# fx-bc-st2: ST-14 backup and recovery production bindings

Lane `st2` of `docs/directives/fx-bc-round7.md` (2026-11-11). It continues
`docs/validation/fx-bc-pwst.md` and implements the production bindings that
`docs/design/backup-recovery-contract.md` listed as unbound.

## Sources

- Windows 98 Resource Kit, chapter 27, `wrkc27_2.htm` ("Troubleshooting
  Tools": Using Registry Checker, Using Microsoft Backup, Using Microsoft
  System Recovery). Read in place under `build/rskt`, not copied.
  - Microsoft Backup supports QIC-80/3010/3020, Travan, DAT, DC 6000, 8mm,
    DLT and removable media, plus "back up to a file" for removable drives.
    Backup and Restore jobs, Backup Options tabs General, Password, Type,
    Exclude, Report and Advanced; Restore Options General, Report, Advanced.
  - Both Backup and Restore write a report; the history of operations is
    `\Program Files\Accessories\Backup\Reports\Report.txt`, sample:
    `Start Job Report`, `Job Name`, `Restore Job Started - <time>`,
    `Processed File Count`, `Total Bytes Before Compression`,
    `Operation Completed - Yes`, `Restore Job Ended - <time>`, `End Job Report`.
  - Microsoft System Recovery (`Pcrestor.bat`) installs a minimal protected-mode
    Windows 98 through an automated Setup script, then a wizard restores system
    and application files through Microsoft Backup.
  - Registry Checker backs the registry up once a day after a successful start,
    keeps `MaxBackupCopies=5`, restores the newest good backup when the registry
    is damaged; an earlier backup is restored with `SCANREG /RESTORE` outside
    Windows (the next start, before the registry is used).
- [PC Plus, August 1998, "Backup" (Windows 98 components)](https://discmaster.textfiles.com/file/35119/PC%20Plus%20SuperCD%2050b%20Issue%20142%20(CD142b)%20(August%201998).iso/full/W98Comp/Access/backup.htm?html=true):
  the job is created from Job > New, Job > Options has the General, Password,
  Type, Exclude, Report and Advanced tabs, the Advanced tab chooses whether the
  Windows Registry is backed up, Preferences can show counts "before backing up,
  restoring or comparing data", the job is saved and then started.
- [Microsoft KB Q146009](https://techshelps.github.io/MSDN/KB/Source/win95x/q146009.htm)
  (Windows 95 Backup): the compare operation after a backup, and the option
  "Verify backup data by automatically comparing files after backup is
  finished"; Backup includes the registry as files it later uses for restore.
  The Windows 98 General-tab wording could not be checked online; the
  CiukiOS label is "Compare original and backup files after backing up".
- [QIC-113G](https://www.qic.org/html/standards/11x.x/qic113g.pdf),
  [QIC-122B](https://www.qic.org/html/standards/12x.x/qic122b.pdf) and
  [samuel/datarescue](https://github.com/samuel/datarescue/tree/main/qic): the
  Windows 95/98 QIC layout already implemented in round 3 (fx-bc-pwst).
- `docs/design/user-security-contract.md` 3.4 (an acknowledged password reset
  must not be revived from a backup) and 3.5 (one batch, one G above the high
  watermark, next_uid above every reserved uid, retired roots never reassigned).
- `docs/design/hardware-baseline.md`: the baseline is parallel ATA, PS/2, VBE,
  FAT32; no SCSI, ATAPI tape, Travan/QIC floppy-controller tape or parallel tape
  device is part of the baseline or of the QEMU twins.

## Repository comparison before this lane

- `apps/sysrecovery/recovery_set.c` had the coordinators only; nothing bound
  `sr_capture_ops`, `sr_restore_ops` or a persistent manifest.
- The account service had no way to hold ACCOUNT/OWNER at one generation pair
  and no offline import; a restore could only have replaced `accounts.db`,
  which the security contract forbids.
- Registry Checker (BT-7) already makes the daily backup at every desktop start
  (`apps/desktop/recovery.c`, `rc_daily` in the SYSTEM broker), restores a
  damaged root automatically and stages `SCANREG /RESTORE` for the next start.
  It had no way to install a CRB that arrives from a recovery set.
- Files Backup had Full, Differential, Verify and Restore, but no Compare job,
  no compare after backup and no job report.

## Decisions and implementation

1. **ACCOUNT/OWNER capture** (`apps/accounts/recovery.c`). `acct_recovery_freeze`
   accepts only the retained SYSTEM registry broker (uid 0, role REGISTRY), runs
   under the worker lock (no request executing), refuses an unfinished owner
   batch (`accounts.db.txn`) or local intent (`accounts.local`), and copies the
   encoded `accounts.db` and the OWNER binding map of every account (uid, key,
   binding generation, root; OWNER-private locators are not exported) at one
   owner generation, re-read after the copy. While the barrier token is held
   every management request answers EAGAIN (`service.c`); thaw re-reads both
   generations and reports EAGAIN when they moved (the capture is retried). The
   OWNER map is a sealed little-endian stream (`CIUKIORS`, SHA-256).
2. **Offline ACCOUNT/OWNER import** (`acct_recovery_plan/import`). The new
   database uses the destination's SID, origin and a G reserved above the
   destination watermark (never the archive's generation); next_uid stays above
   every reserved and imported uid. Accounts that still exist keep the
   destination's credential (3.4: no older password is revived). A source
   account whose uid is retired on the destination returns with a fresh uid and
   root; the map tells the FILES participant where its profile now lives.
   Accounts created after the backup are retired (data kept). The whole vector
   goes through the existing `acct_store_commit` batch, so OWNER RESERVE,
   PREPARE, COMMIT, intents and recovery are the ones already qualified.
3. **Persistent manifest and recovery-set file** (`apps/sysrecovery/recovery_store.c`).
   288-byte explicit little-endian manifest sealed with SHA-256 (layout in
   `recovery_set.h`, independent Python oracle). The `.crs` set file is the
   manifest followed by REGISTRY, ACCOUNT, OWNER and FILES; it is written to a
   temporary name and renamed, so a source that changes while it is written
   (EILSEQ) leaves the previous set intact. The reader is an `sr_source` that
   revalidates the open file's size, inode and device before every read.
4. **Capture broker binding** (`recovery_capture.c`). Hosted by the SYSTEM
   registry broker: ACCOUNT/OWNER barrier, then the machine CRB (`rc_snapshot`,
   no ScanReg rotation) and the FILES spool of every profile root while the
   barrier is held, then thaw; the coordinator hashes the immutable copies.
   Losing the barrier refuses the capture and releases everything; a failed
   thaw keeps the barrier and the copies until `sr_capture_end` retries.
   Per-user registry hives live in the profile roots and travel in FILES.
5. **Setup offline recovery lease and journal** (`recovery_store.c`).
   Admission requires Setup's retained recovery subject, the destination disk
   identity the user confirmed, exclusivity (no mount, paging file, disk log or
   other owner) and the manifest digest the user confirmed. The lease
   (`/System/Recovery/LEASE`) and the manifest are durable before staging;
   `sr_logon_blocked` reports the volume closed to ordinary logon while the
   lease exists. Staging is unpublished; the commit intent (`INTENT`, sealed,
   carrying the manifest and the destination identity) is flushed before any
   participant runs; each completed participant leaves a durable `.done`
   marker so a restart never repeats it; the boot/volume marker `RESTORED` is
   written last, then the lease is released. `sr_setup_pending` and
   `sr_restore_recover` reconstruct the coordinator after a restart: a durable
   intent finishes, its proved absence aborts, a damaged intent stays closed.
6. **REGISTRY participant** (`rc_import`, `regcheck.c`). The verified CRB joins
   the ScanReg backups (an identical copy is reused, so a retried application
   adds nothing) and becomes the restore of the next start, which the broker
   applies before anything uses the registry: Windows 98's `SCANREG /RESTORE`
   behaviour. The daily backup and automatic restore (BT-7) are unchanged.
7. **Microsoft Backup-class jobs** (`apps/files/backup.c`, `disk_ui.inc`,
   `files.c`). New Compare job (fifth job on the Job tab): the whole archive is
   verified first, then every folder and file is compared with the original
   location or the alternate restore folder; byte, size, missing file and
   missing folder differences are counted and shown. QIC sets are compared
   through the staged CRC archive, as restore does. "Compare original and
   backup files after backing up" runs the compare after Full/Differential.
   Every job appends a Windows 98-format entry to the user's
   `Backup/Reports/Report.txt` (newest 64 KiB kept). Italian strings added.
8. **Tape.** No tape transport exists on the hardware baseline or the QEMU
   twins, so no tape device is fabricated. The file-based QIC image path
   (round 3) stays the QIC interchange; the `sr_media` lease/exchange
   coordinator remains ready for a future native transport.

## Round 2: runtime wiring (lead request 2026-11-11 10:31)

Sources and decisions in addition to the above:

- Resource Kit `wrkc27_2.htm`: Microsoft System Recovery boots the Setup
  media, installs a minimal system and then restores from Microsoft Backup;
  Registry Checker restores an earlier registry outside Windows, effective at
  the next start. CiukiOS follows the same split: Setup's rescue console does
  the offline part, the installation's own services finish at its next start.
- `docs/design/user-security-contract.md` 3.5 allows boot SETUP to use the
  OWNER protocol only for a confirmed repair of an identified destination;
  the kernel OWNER manages the mounted system volume only, and in Setup mode
  that is the Setup medium. Setup therefore never writes accounts.db or owner
  bindings of the installation: it leaves the verified ACCOUNT, OWNER and
  FILES streams with a sealed PENDING marker, and the installation's account
  service imports them through the normal batch transaction at its first
  start, before any logon (the logon gate refuses a logon meanwhile).
- The broker-to-account link is the existing kernel-routed ACCOUNTS service
  (call 101 SERVICE_CONNECT, service 2 is open to every process; the account
  service authenticates the kernel-attested REGISTRY role). Operations 10..13
  are new; `security_subject_check` now refuses them to every other role.
- The capture runs on a broker worker thread: the registry broker keeps
  serving registry requests while a long profile archive is written; the
  archive engine's progress pings HELD so the ACCOUNT/OWNER barrier does not
  expire (idle barriers expire after 120 s so a dead broker cannot block
  account management).
- A first-start import that fails transiently stays pending and is retried at
  the next start; damaged streams are abandoned before anything is committed
  (Windows 98 ScanReg drops a damaged backup rather than looping), so logon
  can never stay closed for good.
- The set is written by SYSTEM to `<drive>:\CIUKIREC\SYSTEM.CRS`; the
  request carries only the drive letter.
- Backup's option "Also save a System Recovery set (administrators, Full
  only)" is the CiukiOS form of Microsoft Backup's Advanced option "Back up
  Windows Registry" / Full System Backup.
- Frames reviewed: Setup rescue console (new link), System Recovery page
  (English, Italian), confirmation, interrupted/pending, done, damaged set;
  LOGON Welcome with the recovery notice; Files Backup Job page with the new
  option. Italian strings follow the Windows 98 Italian terms ("Ripristino
  del sistema", "Il programma di installazione", "Registro di configurazione").
- i686 builds use a worktree-local SDK built from this tree (`sdk/build_sdk.py`).

## Not covered by this lane (runtime wiring for the lead)

Superseded by round 2: every item below is now implemented and host-tested;
only QEMU/hardware evidence remains (see the lane report).

- The kernel-routed link from the registry broker to the account service (an
  ACCOUNTS operation restricted to the REGISTRY role that calls
  `acct_recovery_freeze/thaw/release`) and a broker RPC that starts a capture.
  The binding code is linked into the account image; nothing calls it yet.
- The FILES provider in the broker (an archive of every profile root through
  the existing archive engine) and the Setup recovery entry/wizard that calls
  `sr_setup_*` with Setup's subject, the confirmed disk and the ACCOUNT/OWNER
  participant (`acct_recovery_import`) and the FILES participant (restore with
  the uid map). `sr_logon_blocked` must be checked by the logon gate.
- No ABI record was added: every new record is private (accounts service,
  sysrecovery), so no `abi_layout` row applies.
