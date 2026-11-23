# ST-14 Backup and System Recovery service boundary

This implements the interface work requested by the owner in the pwst P2
round; fx-bc-st2 (round 1 and 2 below) binds and wires it and closes ST-14 on the host. The production bindings listed below
must be implemented and reviewed before System Recovery can be advertised.

The Windows 98 behavior is Resource Kit chapter 27, wrkc27_2.htm:
Backup supports tape, removable media and network destinations; System
Recovery installs a minimal protected-mode environment through Setup and
then restores system/application files through Backup. It is not ordinary
Files running with a SYSTEM credential. Format references remain
[QIC-113G](https://www.qic.org/html/standards/11x.x/qic113g.pdf) and
[QIC-122B](https://www.qic.org/html/standards/12x.x/qic122b.pdf).

## Registry component implemented in the production broker

sdk/private/registry_protocol.h reserves operations 40–42 for BEGIN,
READ and END. No public SDK record, syscall or authority is added.
apps/registry/broker.c revalidates the retained administrator on every
operation. BEGIN builds a CRB image in bounded broker memory: later changes
cannot change its pages. fx-w32fix round 4 (2026-11-22): BEGIN commits no
hive. The broker copies the registry from its memory when BEGIN is taken
(the Win32 machine hive as the record its next commit would write, the
native roots' committed texts), and Registry Checker's worker adds the
configuration files from their fixed SYSTEM-owned paths and builds the image
(`rc_capture_export`) while other clients are served; BEGIN is answered when
the image is ready. Until then BEGIN flushed the lazy Win32 hives and read
every file inside the request (`rc_snapshot`). The export
writes nothing to the ScanReg backup directory and never deletes the
oldest backup, so exporting cannot displace a known-good ScanReg recovery
point (Windows 98 keeps five, Scanreg.ini MaxBackupCopies).
A fresh link-bound token identifies the copy; it conveys no authority.
The 64-byte explicit little-endian header carries total/offset/length,
token, source volume, account generation and machine SID. READ is
contiguous and bounded by the existing 8192-byte logical RPC limit.

A changed account generation, machine or volume invalidates the copy.
Revocation, END and disconnect wipe it; pending-stream timeout also closes
the link. Limits reuse Registry Checker's 4 MiB archive cap and the
broker's eight-link cap. It is a **machine-registry component**, not a
coherent account/ownership or all-profile snapshot. Existing Checker
backup/restore policy and CRB format remain unchanged.

## Coherent capture interface and coordinator

apps/sysrecovery/recovery_set.h is a private, in-process service boundary.
It is not an RPC schema or a public SDK header. An untrusted request must
never provide a callback table. sr_capture_begin requires every real
binding; missing callbacks refuse initialization.

The privileged capture broker authenticates a retained service subject,
freezes ACCOUNT/OWNER at a coherent generation pair, and allocates a
nonreused transaction identity. While this barrier is held it captures
immutable REGISTRY, ACCOUNT, OWNER and FILES streams. fx-w32fix round 4
(2026-11-22): the REGISTRY stream's registry part is copied by the registry
broker's own thread between requests while the barrier is held (the capture
worker asks for it and waits), from the broker's memory for the Win32
machine hive; the request that starts the capture commits no hive. REGISTRY/FILES include
every relevant profile. ACCOUNT verifiers never pass through the ordinary
Backup/Files client. Failed partial capture closes every acquired stream
in reverse order, including a partially failed snapshot. Failed thaw
retains the barrier for explicit cleanup retry.

After all snapshots exist, the barrier is released. The coordinator
calculates SHA-256 on the immutable streams, revalidating authority and
all leases at each read. A source descriptor is available only after
successful capture and thaw. Capture close works after caller revocation;
it releases owned resources and cannot grant new access.

Bindings must retain immutable stream versions rather than keep metadata
frozen while files are written to removable media. A FILES stream may be a
broker-owned spool produced by the existing archive engine, whose checksums
and final metadata checks reject files changed during capture. Its recorded
ownership generation must still match the short ACCOUNT/OWNER barrier.
A mismatch requires retry rather than accepting mismatched metadata. This
does not require a VSS-style filesystem snapshot provider or guarantee that
all live file contents represent one instant; Windows 98 Backup does not
supply that guarantee. All-profile registry writers and ownership mutations
still require coordinated service admission.

## Offline restore transaction

sr_restore_start verifies every manifest stream before requesting any
destination write lease. ACCOUNT and OWNER stream generations must match
the manifest's source identity. A real Setup binding admits only an
authenticated offline recovery entry after confirmation of the source
and destination disk identity. It excludes live mounts, pagefiles, disk
logs and other owners before issuing the exclusive lease.

Source generations describe archive provenance; they are never installed
as target allocation watermarks. The native ACCOUNT/OWNER binding must use
[user-security-contract.md §3.5](user-security-contract.md#35-accountowner-batch-transaction-a1-4):
reserve a new G above the target high watermark, retain next_uid above all
reserved/imported ids, map every profile to the destination volume and new
file locators, and retain the complete SID/volume/G batch digest. Neither
abort nor backup restoration lowers either watermark. Retried keys must
carry the same full binding vector. SHA-256 is integrity checking, not
offline authentication; admission still requires the trusted retained
Setup role and explicit identified-destination repair confirmation.

Every stage and mutation revalidates the retained subject and destination
lease. Source data is verified again while staging, catching substitution
between the initial verification and staging. All writes remain
unpublished. A failed prepare is included in reverse-order abort; an
abort failure retains the lease and remaining cleanup work.

The binding persists a commit intent containing the manifest digest,
transaction and destination identity, then flushes it **before** any
participant is applied. An error writing this decision is uncertain:
the coordinator neither applies nor aborts until decision_status
establishes whether the intent exists. A proved absence permits abort;
a proved commit permits idempotent application. Every apply and final
publication can retry without repeating completed participant work.
The volume stays inaccessible to ordinary logon throughout.

Publication checks the ACCOUNT/OWNER generation correspondence, validates
the restored files/registry, flushes data and ownership metadata, and
publishes the boot/volume marker last. Release occurs only after proved
abort or successful publication. Process death must retain the unpublished
volume and durable intent; the recovery bootstrap reconstructs the
coordinator using stable transaction identities, not persisted pointers.
The callback implementation owns this persistent journal and its encoding;
the in-memory C records must never be written as raw disk structures.

## Sequential-media boundary

sr_media_ops specifies complete record I/O, filemarks, rewind, position,
authenticated medium exchange and retained device/medium-generation leases.
The coordinator distinguishes a record, filemark and end-of-media; a
short/zero successful write or invalid transport status fails. Generation
is checked before and after each record.

Exchange must open a new authenticated lease for the requested backup-set
identity and next cartridge number, while retaining the old lease until
the new identity validates. Cancel/error retains the old lease; a wrong
set, cartridge or generation fails and drops only the new lease. Device
numbers and drive letters alone never authorize an exchange. Lease release
must wait for the transport's own DMA/firmware work to finish.

These operations are a private transport contract; no tape or SCSI device
is fabricated when the runtime lacks that transport. A native binding must
implement supported sequential devices and the QIC continuation path,
including filemarks, media prompts, positioning and transport timeouts.

## Acceptance and unbound production work

Host evidence: tests/host/recovery_set_test.c,
tests/host/test_recovery_set.py and the production-broker
tests/host/security/registry_checker_test.c. Fault matrices cover every
snapshot/staging boundary, source mutation, authority revocation, failed
thaw/abort, uncertain commit, each partial application, publication retry,
record/filemark/EOM and wrong/cancelled media exchange. Native i686
compilation uses canonical kernel flags for changed APM units.

## fx-bc-st2 production bindings (2026-11-11)

Evidence and sources: [fx-bc-st2](../validation/fx-bc-st2.md). Implemented
and host-tested:

- ACCOUNT/OWNER capture in the account service (`apps/accounts/recovery.c`):
  REGISTRY-role broker only, worker-locked copy of `accounts.db` and the
  sealed OWNER binding map at one owner generation, management EAGAIN while
  the barrier token is held, thaw re-reads both generations.
- Offline ACCOUNT/OWNER import through the existing `acct_store_commit` batch:
  destination SID/origin, G above the destination watermark, next_uid above
  every reserved/imported uid, live credentials kept, retired uids remapped,
  post-backup accounts retired.
- Persistent manifest (288 bytes, SHA-256 sealed) and `.crs` recovery-set file
  with an identity-revalidating `sr_source` (`recovery_store.c`).
- Capture broker binding of `sr_capture_ops` (`recovery_capture.c`): machine
  CRB and the profile FILES spool captured inside the ACCOUNT/OWNER barrier.
- Setup offline recovery binding of `sr_restore_ops`: lease, confirmed disk and
  set, unpublished staging, durable commit intent, per-part completion markers,
  boot/volume marker last, `sr_setup_pending` + `sr_restore_recover` restart
  reconstruction, `sr_logon_blocked`.
- REGISTRY participant `rc_import`: the CRB becomes the next-start ScanReg
  restore.
- Backup Compare job, compare after backup and the Windows 98 Report.txt.
- Tape: no transport on the hardware baseline; no tape device is fabricated
  and the file-based QIC path remains the interchange.

## fx-bc-st2 round 2: runtime wiring (2026-11-11)

- **Capture request and link.** An administrator's Backup (Full, "Also save a
  System Recovery set") sends RB_RECOVERY_CAPTURE (43) to the SYSTEM registry
  broker with a drive letter only; RB_RECOVERY_STATUS (44) reports progress.
  The broker runs the capture on a worker thread and reaches the account
  service over the kernel-routed ACCOUNTS endpoint with its REGISTRY role:
  ACCOUNTS ops 10 FREEZE, 11 READ (256-byte pages), 12 HELD, 13 THAW, REGISTRY
  role uid 0 only (account service and kernel `security_subject_check`), the
  barrier token bound to the capture, idle barriers expire after 120 s, a
  service close wipes the copies. The broker writes
  `<drive>:\CIUKIREC\SYSTEM.CRS` (superseded by fx-sfix-r7 below) itself; no path comes from the request and
  the ACCOUNT verifiers never enter a user process.
- **FILES provider.** The OWNER stream names every profile root; the broker
  archives each existing root with the archive engine (`recovery_files.c`,
  POSIX volume adapter), pinging HELD from the engine's progress.
- **Setup wizard.** Rescue console > "Restore an installation from a System
  Recovery set": choose the set and an identified installation (its
  machine.sid volume), confirm, run `sr_offline_restore`. An interrupted run
  is finished or aborted the next time the page opens. Setup cannot reach the
  kernel OWNER of an installation it does not run, so, as ScanReg restores the
  registry at the next start, it installs REGISTRY as the next start's
  ScanReg restore and leaves ACCOUNT, OWNER and FILES with the sealed PENDING
  marker in `\System\Recovery`.
- **First start.** The account service (`recovery_boot.c`, at open, before
  any logon) checks every stream against the marker, imports ACCOUNT/OWNER
  through the batch transaction (UIDMAP written first: never imported twice),
  restores the profiles with the uid map, then removes the streams and the
  marker. A transient failure stays pending (retried at the next start);
  damaged streams are abandoned before any commit (the installation keeps its
  accounts), so a bad set can never keep logon closed for good.
- **Logon gate.** LOGON refuses a new logon (EBUSY, message 11 "System
  Recovery is restoring...") and withholds the automatic logon while
  `sr_logon_blocked("")` reports the lease or the PENDING marker.
- **Tape.** No transport on the hardware baseline; file-based QIC images remain.

Remaining for the lead: QEMU/hardware evidence of the runtime paths (see the
lane report); physical tape is out of the baseline.

The lead must cross-review this private interface contract against
user-security-contract.md and cd-setup-plan.md before freezing public
records or enabling a recovery entry. Current rescue raw-disk restrictions
and ordinary Files permissions have not been weakened.

## fx-sfix-r7: cross-review fixes (2026-11-12)

Supersedes the destination and first-start rules of round 2 where they
differ; record and sources in [fx-sfix-r7](../validation/fx-sfix-r7.md).

- **Where a set lives.** The set holds every account's PBKDF2 verifier and
  every profile. The kernel denies reads only under `POLICY_SECRET`
  (`src/kernel/fs/security_policy.c`); removable FAT is shared transport
  (user-security-contract.md 6.1) and every other folder or volume is readable
  by every user. Until the ACCOUNT and FILES streams can be sealed with a key
  that only an administrator holds, the broker writes the set only at
  `C:\System\SysBckup\SYSTEM.CRS` (Registry Checker's SYSTEM-only folder,
  `SR_SET_PATH`) and refuses every other drive with `EACCES`; Backup always
  asks for C:. Setup reads a set only from that folder of an identified
  installation (a `\CIUKIREC` set elsewhere could be written by any user).
  Limit: a set on the same disk does not survive the loss of that disk.
- **Same installation only.** Accounts are matched by uid, which names an
  account only inside one installation. The set's SID must equal the
  destination's `machine.sid`: Setup refuses another installation's set at the
  confirmation, `sr_offline_restore` returns `EXDEV`, `acct_recovery_plan`
  returns `EXDEV`.
- **Rename never replaces.** Every durable write removes the old file before
  its rename (an identical file is kept as a retried step); a set replaces
  the previous one through `<set>.old`, which `sr_set_open` reads after a cut
  and the next write puts back; a stale `<set>.crs~` never blocks the drive.
- **First start.** PENDING is removed first, then the streams, UIDMAP and
  RESTORED are wiped (`sr_boot_sweep`, never under a lease); leftovers of a
  cut are swept at the next start. Missing or damaged streams, a damaged
  UIDMAP or marker, another installation's set and any refusal of the plan
  abandon the import before a commit; after the commit only the profiles can
  fail and they are reported. Only I/O, memory and busy errors stay pending.
- **Rescue page.** A first-start import that never finished (or a damaged
  PENDING marker) is shown and can be given up ("Cancel import",
  `sr_boot_abandon`); the installation keeps its accounts.
