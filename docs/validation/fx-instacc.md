# fx-instacc: three acc-installers failures on image 6c026c17

Directive `docs/directives/fx-instacc.md`. Evidence (lead's QEMU runs, read only): image
`6c026c17c106370bca2dc462e86e80a3a1d83e41ad29cfbcc544d69d6a6564e1`, build `03d38f770` (dirty),
runner `1c77a6b97`, run directories under
`/home/peronslayer/Desktop/CiukiOS-wt-beta-img53L/build/test-runs/acc-installers/`. The kept qcow2
overlays were read on the host by a read-only qcow2/FAT32 reader (scratch, not committed) over the
unchanged base image (SHA-256 re-checked: `6c026c17…`). No QEMU was run for this work.

## 1. acc-installer-iexpress (9e3ea3e8): the authored stub cannot delete its own copy of a CD file

Evidence. `SETUP.EXE` (`tests/win32/fixtures/installers/infchain.c`) exits with 16 after
`DeleteFile …\Temp\CICF4C8.TMP\fixture.cab error=5` and `RemoveDirectory … error=145`. On the overlay the
left-over `fixture.cab` has FAT attribute `0x01` (read-only).

Cause. The stub copies `D:\INFCHAIN\FIXTURE.CAB` into its temporary tree with `CopyFileA` (for
`LaunchINFSectionEx`). Every ISO 9660 file is read-only (`src/kernel/fs/iso9660.c` `FS_RO_READONLY`), the
copy keeps the attribute, and `DeleteFileA` of a read-only file is `ERROR_ACCESS_DENIED`. CiukiOS answers as
Windows does; the fixture is wrong:

- Microsoft, [CopyFile](https://learn.microsoft.com/en-us/windows/win32/api/winbase/nf-winbase-copyfile):
  "File attributes for the existing file are copied to the new file … a copy created through a call to
  CopyFile will also have the FILE_ATTRIBUTE_READONLY file attribute."
- Microsoft, [DeleteFile](https://learn.microsoft.com/en-us/windows/win32/api/fileapi/nf-fileapi-deletefilea):
  "If the file is a read-only file, the function fails with ERROR_ACCESS_DENIED. To delete a read-only file,
  first you must remove the read-only attribute."
- Wine 10.0: `dlls/ntdll/unix/file.c` `get_file_attributes` (no write bit, as on a CD mount →
  `FILE_ATTRIBUTE_READONLY`), `dlls/kernelbase/file.c:587-589` (`CopyFileExW` keeps the read-only
  attribute), `server/fd.c:2004-2008` (`STATUS_CANNOT_DELETE` for a file without write permission),
  `dlls/advpack/files.c:351,360` (`DelNode` clears the attributes with `FILE_ATTRIBUTE_NORMAL` before
  `RemoveDirectory`/`DeleteFile`).

It is not the fx-hlacc3 loaded-image refusal (that answers 5 only for a mapped EXE/DLL; `fixture.cab` is
neither) nor a sharing conflict (that answers 32). The H1 twin passed because its D: was written with mode
0644, so the adapter (`host_services.Session.fat_attributes`: read-only = no host write bit) never reported
the CD's read-only bit.

Introduced by `c510e8222` (f5-15A2 amendment 6, the `CopyFileA(cab,tempcab)` step) with the cleanup of
`34dd3399c`; latent until `6e68524f4` (fx-inst-acceptance) ran the stub from the read-only installer CD.
This run is the first QEMU run of the case.

Fix. `infchain.c` removes its tree as advpack's `DelNode` does (`SetFileAttributesA(…, FILE_ATTRIBUTE_NORMAL)`
before each `DeleteFileA`/`RemoveDirectoryA`); a cleanup failure is now code 27, apart from the child's 16.
The twin's D: is read-only as on QEMU (`test_installer_media.read_only_disc`: files 0444, folders 0555), so
the original stub fails there with 16 (reproduced) and the fixed one passes with no `CIC*` tree left. The stub's
host cleanup model (`tests/host/win32/installers/temporary_tree_test.c`) gains a `SetFileAttributesA` stub that
asserts the attribute reset touches only the stub's own reservation or tree.
`tests/win32/fixtures/nsis/expected.json` pins the rebuilt `infchain.exe`
(`1f8341abd5abe71201a824aebe2cd269dc26fbd53d36efe878e38992279bcd29`, two identical builds; the other
fixture hashes are unchanged).

## 2. acc-installer-nsis3-authored (00f1da66): the runner reads the registry where it no longer is

Evidence. `acceptance checks failed: copied`; the files and `Readme.lnk` match, `registry_present`
`…\Uninstall\CiukiNsis3Fixture` has count 0. On the overlay the key is committed in
`C:\CiukiOS\System\Security\Registry\Machine\SYSTEM.CRG.0` (sequence 3, with DisplayName, DisplayVersion,
InstallLocation, Publisher, UninstallString).

Cause. `scripts/test/win32_inventory.py` `registry()` read only `C:\WINDOWS\{SYSTEM,USER}.CRG.<slot>`.
Since sec-k06 (`abf4195a4`, 2026-10-27) the store is secured (`apps/w32srv/storage.c` `filename()`,
`apps/registry/main.c`; contract `docs/design/user-security-contract.md` 6.2): HKLM and HKU\.DEFAULT in
`/System/Security/Registry/Machine`, each user's HKU\<SID> in `<profile>/Settings/Registry`. On the image the
runner therefore saw no key at all (0 of 1821): every `registry_present` probe failed and every
`registry_absent` probe passed vacuously (`acc-installer-msi`, `acc-uninstall-win32`). The host fixtures
(`tests/host/test_win32_native_evidence.py`) still put the hives in `C:\WINDOWS`, so the host tests stayed
green. `registry_present` arrived with `6e68524f4`; the reader has been blind since `abf4195a4`.

Fix. `win32_inventory.hive_pairs()`: the secured machine pair(s), every profile's `Settings\Registry` pair
(a mounted user hive is written as kind 1), and the legacy `C:\WINDOWS` pairs only on a volume without a
secured machine hive (on a secured volume they are the unowned v1 inputs the broker quarantines,
`apps/registry/restart_posix.c rj_posix_legacy`). On the failed overlay the runner's disk check now passes
(count 1); with the HEAD module it fails as in the evidence.

Not changed: `EXCLUDED` (host) and its guest mirror (`src/probes/win32_installers/title_controller.h`) still
list only the legacy hive names, so the secured hive files appear in file deltas (machine ones as `system`,
the per-user ones as ordinary changes). Changing it needs both sides at once (`compare_guest`).

## 3. acc-installer-restart (1eeb69bb): no restart processing in a logon session

Evidence. shellaudit exits 0, Start > Shut Down > Restart reboots, the second boot logs on, and
`[win32] restart begin flags=2` never appears; on the overlay `C:\Windows\WININIT.INI` is still present.
The second boot also logs `startup: snapshot failed: 84` (EILSEQ); the first boot logged
`snapshot ready entries=0`.

Windows behaviour. Windows 9x processes `WININIT.INI` `[rename]` at the next start and retires it
(Microsoft KB Q140570; Wine 10.0 `programs/wineboot/wineboot.c` `wininit()` → `wininit.bak`), then
HKLM RunServicesOnce, HKLM RunOnce (synchronous) and HKCU RunOnce (`wineboot.c:1914-1930`;
[Run and RunOnce](https://learn.microsoft.com/en-us/windows/win32/setupapi/run-and-runonce-registry-keys)).

Cause. In a logon session w32srv is `session_only` (`apps/w32srv/security_io.c`), and sec-k06
(`abf4195a4`) gated the v1 pass off there (`apps/w32srv/restart.c`: `ws_restart_pending` 0,
`ws_restart_begin`/`_next`/`_end` 120). The contract's replacement, the schema-2 personal and machine
journals (`user-security-contract.md` "Restart journals and deferred work"; `apps/registry/restart.c`
`rj_open/rj_admit/rj_replay/rj_reconcile`), has no producer and no consumer: `rj_open` is never called, and
the broker only quarantines the legacy inputs (`apps/registry/main.c`, `rj_quarantine_run`). The desktop's
boot check (`W32R_SHUTDOWN_POLL` flags 1, `apps/desktop/win32_restart.c desk_restart_idle_result`) therefore
gets disposition 0 and never begins. fx-inst-shellreboot (`298a164a5`) and the case (`6e68524f4`) were
validated on H1, whose bridge drives `ws_restart_*` directly on an unsecured `wr_init` store.
Reproduced on the production w32srv dispatcher and desktop driver: `tests/host/win32/shell/shell_test.c`
mode `secured` (session store: disposition 0, no begin, `BEGIN` 120, WININIT and RunOnce untouched; the same
inputs on the unsecured store: `[win32] restart begin flags=2`, `[rename]` applied, both RunOnce commands
handed).

Not fixed here: the schema-2 wiring is a security-architecture change (admission of machine work with an
administrator check on the original requester, broker-side file maintenance, same-uid replay at the next
logon). It needs the lead's decision, a directive and a cross-review (report, "Decisions needed").

The snapshot EILSEQ is unexplained: none of the snapshot's sources (w32srv startup list, libreg, the
launch-record check) produce 84; the kernel does for a strict FAT long-name check (`src/kernel/fs/fat.c
next_entry`), an invalid path name (`src/kernel/fs/path.c`) or a policy child name
(`src/kernel/fs/security_policy.c:188`). The overlay has no strict long-name violation in any of its 263
directories. The failure record now names the step (`startup: snapshot failed: <errno> step=<registry|folder|
personal-folder|desktop-root|selection|ready>`, `apps/desktop/startup.c`), so the next run locates it.

## Round 2 plan (lead decision 1 (a), 2026-11-24): owned restart journals on the secured path

Written before the code, as the lead asked. Binding text: `docs/design/user-security-contract.md`
"Restart journals and deferred work (A1-8, sec-k06)"; library `apps/registry/restart.c`.

### Windows behaviour (primary sources)

- Windows 9x applies `WININIT.INI` `[rename]` at the next start, before the GUI, then renames it
  `WININIT.BAK` (Microsoft KB Q140570, cited in `apps/w32srv/restart.c`; Wine 10.0
  `programs/wineboot/wineboot.c:1088-1140` `wininit()`: `NUL=` deletes, `dest=src` moves with
  replace, then `wininit.ini` -> `wininit.bak`). The Windows 98 Resource Kit, appendix D
  (`wrkappd_3.htm`, `wininit.ini,DIRNUL,,"%25%\Desktop\Online~1=1"`) adds `[DIRNUL]`.
- Order after the start (Wine 10.0 `wineboot.c:20-43` and `:1910-1930`, from KB 137367, 179365,
  232487, 232509): wininit; HKLM `RunServicesOnce` (9x, before the logon prompt: Resource Kit
  chapter 10, `wrkc10_5.htm`, "before Windows displays the logon prompt"); after logon HKLM
  `RunOnce` **synchronous** (each command ends before the next), RunOnceEx (KB 232509), HKLM/HKCU
  `Run`, StartUp, HKCU `RunOnce`. Each RunOnce value is deleted before its command runs
  (`wineboot.c:1256-1320 process_run_key`, Microsoft
  [Run and RunOnce](https://learn.microsoft.com/en-us/windows/win32/setupapi/run-and-runonce-registry-keys)).
- `ExitWindowsEx(EWX_REBOOT)` "shuts down the system and then restarts the system"
  ([ExitWindowsEx](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-exitwindowsex)).

Deviation required by the contract: RunServicesOnce does not run as SYSTEM before logon ("Never
execute a caller command as SYSTEM"); it runs first among the initiating administrator's
program jobs in that administrator's next session.

### Components

1. **Library** (`apps/registry/restart.c/.h`). Unchanged wire format and rules. Added:
   `rj_admit_batch` (one identity/authorization pass and **one** seal for all jobs of an
   admission: the WININIT lines, the WININIT retirement and the queue values either all enter
   or none; overflow is refused before persistence), `rj_maintain` (broker-only machine file
   maintenance without a client lease: for each FILE job it re-reads the initiating account,
   requires it enabled and still an administrator, revalidates the recorded proofs, then
   PREPARED -> APPLY_REQUIRED -> apply -> APPLIED -> COMPLETE with a seal at each step; a job whose
   initiator lost the right stays PREPARED, "held"), read-only accessors (`rj_count`, `rj_job`).
2. **Broker engine** (new `apps/registry/restart_work.c/.h`, linked into the REGISTRY service):
   owns the machine queue (`/System/Security/Restart/machine.v2` through `rj_store` +
   `rj_posix_io`) and opens a user's personal queue (`<profile>/Settings/Restart/personal.v2`,
   POLICY_SECRET in `src/kernel/fs/security_policy.c`) per request. Backend callbacks:
   `read/write` = `rj_store_*`; `account` = the broker's ACCOUNTS binding; `authorize` = the
   policy and proofs below; `apply` = the file operation; `launch` = hand the command to the
   requesting desktop link (the broker never starts a process); `quarantine` = the existing
   legacy evidence pass.
3. **Protocol** (private, `sdk/private/registry_protocol.h`; next free REGISTRY operation
   numbers after `RB_RECOVERY_STATUS`=44 on main): `RB_RESTART_ADMIT`=45,
   `RB_RESTART_STATUS`=46, `RB_RESTART_NEXT`=47, `RB_RESTART_APPROVE`=48. All take a 32-byte
   request (version 1) and answer a 32-byte record (+ command text for NEXT). Only a direct
   link with the kernel role DESKTOP (6) is served (`CIUKI_SECURITY_ROLE_W32SRV` = 7 and every
   other role are refused: "per-session w32srv cannot write/replay machine work"). No syscall,
   message number or public SDK header changes.
4. **Desktop** (`apps/desktop`): the initiating session's desktop sends ADMIT when the user's
   restart (or shut down: Windows 9x processes WININIT at the next start, whatever ended the
   previous one) passes the G3 end of session, before `logon_end`; an accepted
   `ExitWindowsEx(EWX_REBOOT)` / installer prompt in a logon session becomes that same real
   restart (the virtual restart cannot run machine maintenance in a session); at logon the
   boot check asks STATUS and the existing driver (`win32_restart.c`) replays the session's
   program jobs through NEXT, waiting for each child (synchronous). The G21 logon pass starts
   after that replay (Windows order: RunOnce before Run/StartUp).
5. **w32srv**: unchanged. Its v1 pass stays off in a session (`session_only`); the legacy v1
   quarantine (`rj_quarantine_run`) stays for unowned inputs.

### Records (schema 2, `restart.c` layout)

- WININIT line -> RJ_FILE, phase 1, `registry_identity` = SHA-256 of the WININIT.INI bytes,
  `registry_generation` = line number; mask RENAME(1) (`target`=dest, `source`=src),
  DELETE(2) (`source`), RMDIR(4) (`source`, `[DIRNUL]`), RETIRE(8) (`source`=WININIT.INI,
  `target`=WININIT.BAK, last job). Proof bytes 112..191: SHA-256 and size of the content the
  source holds when the line runs (lines are simulated in order, so a later line that moves an
  earlier line's result is bound to that content), flags.
- Queue value -> RJ_PROGRAM, phase 2 RunServicesOnce, 3 HKLM RunOnce, 4 RunOnceEx (sections in
  name order, `Depend` skipped), 5 HKCU RunOnce (personal); mask LAUNCH(1) or CONSUME(2) (a
  RunOnceEx `dll|function` entry or a non-string value: consumed and counted, no process, as
  `apps/w32srv/restart.c` did); `arguments` = the command line (REG_EXPAND_SZ expanded),
  `executable` = the resolved native program path (`/` for CONSUME), `cwd` = `/WINDOWS`;
  `registry_identity` = SHA-256 over hive, key path, value name, type and data;
  `registry_generation` = the hive's commit sequence. Proofs: executable SHA-256 and size
  (or "absent").
- Admission moves the values: the batch is sealed first, then the admitted values are deleted
  and the hive committed. A crash between the two leaves both; the broker's boot step deletes
  every value whose identity equals a pending job before any session is served, so the G21 logon
  pass never sees journalled work.

### Authorization (`authorize`, admission and replay)

- Machine admission: direct DESKTOP link, administrator now and in the account store
  (`identity()` in `restart.c`); a standard user's ADMIT admits only personal work and reports
  the machine inputs left pending.
- File targets (both operands): C: only, canonical, no device names; refused: `/System`,
  `/CiukiOS` (native layout: system, users, shared roots), `/CIUKILDR`, `/BOOT.CFG`,
  `/RECYCLER`, `/RECYCLED`, `/Programs/setup`, `/Windows/Profiles` (layout-0 profiles), hive
  slots anywhere, and in `/Windows` the restart inputs and service files (`SYSTEM.CR*`,
  `USER.CR*`, `SERVICE.CR*`, `CIUKIRST*`, `WININIT.*`); RMDIR also refuses every fixed shell
  folder (`src/shared/native_machine_locations.inc`). These are the paths an administrator
  cannot change or that belong to another user (`security_policy.c` SEALED/SECRET/PROFILE).
- Apply (boot, broker): RENAME runs when the source still has the recorded hash (target
  replaced); already applied if the source is gone and the target has it; anything else is a
  replacement: CANCELLED with a record. DELETE likewise. RETIRE renames WININIT.INI only while
  it has the admitted hash (a rewritten file is unowned input again).
- Program replay: same uid as the initiator (`rj_replay`), machine jobs only for a current
  administrator; the broker re-hashes the executable (a recorded "absent" executable must
  still be absent) and refuses a replacement (CANCELLED). HANDED is durable before the reply
  carries the command; an uncertain HANDED job is held (STATUS counts it), never re-run.

### Approval of held work (standard user's restart)

A standard user's restart leaves the machine inputs (WININIT.INI, HKLM queue values) where they
are; nothing enters the machine journal ("administrator check ... before durable admission").
A job admitted by an administrator whose account was later disabled or demoted stays PREPARED
(held). At an administrator's logon STATUS reports both; the desktop asks (Yes/No) and Yes sends
APPROVE: `rj_reapprove` re-queues each held job under the approver, and the pending inputs are
admitted with the approver's identity. A standard user sees an information notice instead.
Both are applied at the next restart (file jobs at boot, program jobs in the approver's next
session).

### Failure modes

- Broker not ready at boot (installation identity or ACCOUNTS unavailable): the boot step is
  retried every second; STATUS/NEXT answer EAGAIN until it succeeds.
- Malformed `machine.v2`: the queue is closed with an error (`rj_open` -EIO), recorded; nothing
  falls back to WININIT.INI.
- Admission failure (I/O, overflow, broker unavailable): the restart proceeds; the inputs stay
  where they were (pending) and are recorded.
- Crash during apply: APPLY_REQUIRED is resolved against the recorded hash (finish or recognize
  as done); during a program hand-off: HANDED is held.

### How `[win32] restart begin flags=2` is produced

Boot 1 (administrator): shellaudit writes WININIT.INI and the HKLM values; Start > Restart ->
G3 -> power sequence -> ADMIT (machine: 2 WININIT lines + RETIRE + RunOnce + 2 RunOnceEx values)
-> LOGON restarts. Boot 2: the REGISTRY service's boot step applies the file jobs before any
request (`[registry] restart boot ... applied=3`; FINAL.DAT, WININIT.BAK). At logon the
desktop's idle worker asks STATUS (program jobs pending for this uid: 3) -> boot disposition 1 ->
the existing driver begins (flags 2) -> stage BEGIN goes to RB_RESTART_NEXT (begin), and the
desktop writes `[win32] restart begin flags=2` through `desk_diag_record` (diagnostic call 2:
`[user N] ` envelope); NEXT hands ONCE.EXE (launched by `runonce.exe`, waited for), consumes the
`dll|function` entry and hands EX.EXE; END -> `[win32] restart complete handed=3` (same
writer) and the driver's `[console] [win32] restart complete value=0`.

### Round 2 implementation notes (after the plan)

- Additions found while testing: `rj_compact` (COMPLETE records leave at each boot step; CANCELLED
  records stay as evidence until an admission needs their space, oldest first; the header's next id
  is kept, so ids are never reused) — without it the 64-record bound fills with finished work.
  Program jobs wait for their initiator's earlier file jobs (a desktop restarted in the same boot,
  or an approval, hands no RunOnce command before the next boot step applied the WININIT lines).
  A transient apply error leaves its job (and the later lines of the same WININIT.INI) for the next
  start instead of stopping the whole pass.
- The kernel refuses rename/delete of a FAT read-only file (fx-xf5 semantics); the broker does not
  clear the bit, so such a WININIT line is cancelled with a record.
- `desk_restart` keeps the logon-session flag in its state (`secured`), not in the ops record (the
  positional ops initializers of the existing fixtures stay valid).
- Records: broker `[registry] restart admit|boot|wininit|hand|replay|approve|reconcile ...`
  (diagnostic call 2); desktop `[win32] restart begin flags=%x` / `restart complete handed=%u`
  (`desk_diag_record`), `[desktop] restart admission ...` and
  `[win32] restart journal status ...` (console).
- Lead decision 2: `EXCLUDED`/`title_controller.h` list the secured machine slots
  (`C:\SYSTEM\SECURITY\REGISTRY\MACHINE\{SYSTEM,USER}.CRG.`) and the machine restart journal
  (`C:\SYSTEM\SECURITY\RESTART\`); a mirrored per-profile rule (`PROFILE_ROOTS`/`PROFILE_EXCLUDED`,
  `title_profile_excluded`) covers `<profile>\Settings\Registry\USER.CRG.0/1` and
  `<profile>\Settings\Restart\*` in both layouts. The parity test compares both lists.
- Lead decision 3: `test_is5boot.cd_services` reports FILE_ATTRIBUTE_READONLY for every entry of
  the disc tree (files and folders) whatever the host permissions (ISO 9660 `FS_RO_READONLY`).

## Round 3 plan (lead decisions on round 2, 2026-11-24 02:55)

Written before the code. Decisions 2 (Shut Down also admits) and 3 (EWX_REBOOT is a real restart
in a logon session) are confirmed; decision 5 is a follow-up (below).

### Decision 1: G21 leaves the HKLM *Once queues to the restart journals in a logon session

Windows behaviour: Windows 9x runs HKLM `RunServicesOnce` "before Windows displays the logon
prompt", once ("Subsequent computer restarts will not cause Disk Defragmenter to run again",
Resource Kit chapter 10, `wrkc10_5.htm`); HKLM `RunOnce` runs at "the subsequent system startup"
(chapter 27, `wrkc27_2.htm`, WUCheckShortcut). Wine 10.0 `programs/wineboot/wineboot.c:20-43`
(order from KB 137367/179365/232487/232509) and `:1910-1925`: wininit, `RunServicesOnce`, then
HKLM `RunOnce` synchronous, in wineboot, i.e. at the start of the system, not at each logon;
`:1927-1932` HKLM/HKCU `Run` and StartUp follow. HKCU `RunOnce` is per user at that user's logon
(the same comment). Before this round, G21's logon pass (`apps/desktop/startup.c`) consumed and
launched HKLM `RunServicesOnce`/`RunOnce` (sources 0 and 2) at every desktop start, with the logged-on
user's credential; G21 never processed `RunOnceEx`.

Change: `desk_startup_begin(skip, logon)`; in a logon session (`d->logon_session`) the worker
removes sources 0 and 2 from the snapshot before dispatch (`desk_startup_leave_machine_once`):
they are neither consumed nor launched, stay in the hive for the next restart or shut down of an
administrator's session (admission into `machine.v2`, round 2) or a standard user's pending notice,
and are recorded (`startup: HKLM RunOnce: <name>: left to the restart journals`). HKLM/HKCU `Run`,
HKLM `RunServices`, the StartUp folders and HKCU `RunOnce` (source 3) keep G21's current
behaviour. A desktop that is not a logon session (unsecured, test or gate desktops) is unchanged.
The System > Startup listing still shows the pending values (they still exist).

### Decision 4: uncertain HANDED jobs are reconciled by their initiator

Windows behaviour: a RunOnce value is deleted before its command runs, so a crash never repeats
it (at most once); the `!` prefix defers the deletion until the command succeeded (at least once)
([Run and RunOnce](https://learn.microsoft.com/en-us/windows/win32/setupapi/run-and-runonce-registry-keys);
Wine 10.0 `process_run_key`, `wineboot.c:1256`). The contract (A1-8: "Persist HANDED before
executing a program. If crash leaves launch completion uncertain, hold for explicit
reconciliation; no automatic duplicate launch") leaves the choice to a person. The lead decided
that the initiator answers, per job, "Did <program> finish?" Yes / No / Later.

Components and records:

- `restart.c rj_reconcile(q, lease, id, completed)`: `completed` 0 cancels, 1 marks COMPLETE
  (unchanged), new 2 = "not finished, run it again": in one seal the HANDED record becomes
  CANCELLED (evidence) and a copy enters as PREPARED with a new, never reused id, the caller's
  session and account generation, the same initiator, phase, strings and the original proof (the
  program's hash bound at admission; the replay re-checks it, a replaced program is cancelled).
  Same checks as before: caller identity (machine: still an administrator), job HANDED, caller is
  the initiator; full journal: ENOSPC (the broker compacts first).
- Private REGISTRY operations 49 and 50 (next free after `RB_RESTART_APPROVE`=48):
  `RB_RESTART_UNCERTAIN` (argument: index) answers the index-th HANDED job of the caller (machine
  jobs it initiated while it is an enabled administrator, then its personal ones): state (0 found,
  1 none), scope, kind (1 launch, 2 value consumed without a process), job id (u64), total, command
  bytes and the command. `RB_RESTART_RECONCILE` (argument: 1 finished, 2 run again; bytes 8-15 job
  id, 16-19 scope) calls `rj_reconcile`. Both are DESKTOP-link only, as the other `RB_RESTART_*`.
  Record: `[registry] restart reconcile uid= job= scope= answer=finished|again error=`.
- Desktop (`win32_restart.c`, host-testable): `desk_restart_uncertain_collect` lists the caller's
  uncertain jobs once per logon (at the boot check, after STATUS reported `uncertain>0`), settles a
  consumed value as finished without asking (it started no process) and keeps the launch jobs (at
  most 16 per logon; the rest are asked at the next logon). `win32_native.c` shows one question per
  job after the replay and the approval notice, never over another dialog: three buttons Yes /
  No / Later (`SH_CONFIRM_RESTART_UNCERTAIN` in `shell.c`; Esc and the close button are Later).
  Yes -> RECONCILE finished; No -> RECONCILE run again, then the replay driver runs the new job at
  once (`desk_restart_begin(..., flags 2)`, synchronous as at logon); Later -> nothing, the job stays
  HANDED and is asked again at the next logon. Records `[win32] restart uncertain job= answer=`.
- Strings: English and Italian (Windows 98 Italian: &Sì / &No; "Più tardi" as CiukiOS Update's
  "Later" in `apps/accessories/po/it.po`).

Failure modes: a RECONCILE error (EAGAIN busy, EACCES no longer the initiator or not an
administrator, ENOSPC) leaves the job HANDED and shows the error; the question comes back at the
next logon. A crash after the RECONCILE seal is idempotent (the job is no longer HANDED: EINVAL
on a repeat, nothing listed). Bob never sees Alice's jobs (initiator check on both operations).

Host test: `tests/host/security/restart_work_test.c` mode `uncertain` (production broker, journals,
engine and desktop functions): crash evidence made by rewriting a COMPLETE program record as
HANDED in `machine.v2`/`personal.v2` (checksum recomputed), then the boot step, STATUS uncertain,
collection (the consumed value settled silently), Yes, No (the program handed again by the replay
driver), Later (still uncertain at the next boot), Bob and w32srv refused, malformed requests
refused. `win32_broker_test.c` adds `rj_reconcile(..., 2)`.

### Decision 5 (follow-up, not in this round)

The broker-side file policy list (`rw_allowed`) stays. Follow-up: a kernel access check of a path
as the recorded administrator's credential would make the WININIT file policy exact; it needs a
kernel/ABI change and its own directive.

## Round 4 plan (lead decisions on round 3, 2026-11-24 04:00): the 13 review findings

Written before the code. Input: `build/codex/review-round2.md` (Codex design-conformance review of round 2,
`755d06e59`; 7 P1, 6 P2). Each finding gets a host test that fails on the round 3 code (`eee72e96a`) and
passes after its fix, in the review's order. Binding text stays `docs/design/user-security-contract.md`
"Restart journals and deferred work (A1-8, sec-k06)".

### Primary sources (beyond those of rounds 2-3)

- POSIX `rename()` (IEEE Std 1003.1-2017, XSH rename): "If the link named by the new argument exists, it shall
  be removed and old renamed to new. In this case, a link named new shall remain visible to other threads
  throughout the renaming operation and refer either to the file referred to by new or old before the operation
  began." CiukiOS implements it for FAT as one transaction (`src/kernel/proc/posixpath.c` `rename_inner` /
  `rename_commit`, `FAT_TX_RENAME_REPLACE`); the same-object case returns 0 without a mutation
  (`a.node == b.node`). Round 2's comment ("the CiukiOS VFS refuses a rename over an existing name") was wrong.
- Microsoft, [MoveFileEx](https://learn.microsoft.com/en-us/windows/win32/api/winbase/nf-winbase-movefileexa)
  (`MOVEFILE_REPLACE_EXISTING`, `MOVEFILE_DELAY_UNTIL_REBOOT`: the move happens at the next start, before
  programs run). Wine 10.0 `programs/wineboot/wineboot.c` `wininit()` performs each `[rename]` line with
  `MoveFileExW(src, dst, MOVEFILE_REPLACE_EXISTING)` — a replacing move, never delete-then-move.
- Microsoft, [CreateProcessA](https://learn.microsoft.com/en-us/windows/win32/api/processthreadsapi/nf-processthreadsapi-createprocessa):
  with `lpApplicationName` set, "the function does not use the search path"; with it NULL the first
  white-space-delimited token is the module name and is searched. CiukiOS: `sdk/win32/kernel32/process.c`
  (first token, quoted or up to a blank) and `src/kernel/proc/win32/process.c` `executable()` (search order).
- Wine 10.0 `programs/wineboot/wineboot.c:24-42` (the order comment cited by the review): after logon
  "HKLM\…\RunOnce (synchronous)", then "HKLM\…\Run" and "HKCU\…\Run" "(asynchronous)", "Startup folders
  (asynchronous)", "HKCU\…\RunOnce (asynchronous)"; `:1927-1932` `ProcessRunKeys(HKCU, "RunOnce", TRUE, FALSE)`
  after `ProcessStartupItems()` (the last argument FALSE: no wait).
- Kernel boot counter: `struct ciuki_recovery_status.boots` (`abi.h`; `src/kernel/core/bootstat.c` increments the
  persistent boot-status record at each start); already the REGISTRY service's boot identity for LOADED.CRG
  (`apps/registry/main.c boot_identity`, fx-xf5 round 3) and fx-schtasks's.

### Finding 1 (P1): resolved-object authorization — new kernel call

The broker mutates files as SYSTEM, so a string denylist (`rw_allowed`) cannot be the authority: an 8.3 alias
(`/WINDOWS/SYSTEM~1.0` for `SYSTEM.CRG.0`) passes it while the kernel resolves the alias to the hive slot. The
authority becomes the kernel's own resolved policy evaluated **as the initiating account**; `rw_allowed` stays as
an additional narrowing (devices, restart inputs, fixed shell folders), never as the grant.

New security operation (call 101), next free after `CIUKI_SECURITY_SERVICE_FILE`=22 (the highest on this
integration head; the local `main` ref's `abi.h` has no operation above `CIUKI_SECURITY_SESSION_LAUNCH`-era
numbering beyond 15): **`CIUKI_SECURITY_PATH_CHECK` = 23**. Caller: a live SYSTEM process with the kernel role
REGISTRY only (EPERM otherwise). Arguments: `spawn_address` = the record, `output_address`/`output_bytes` = the
same record back (400 bytes); every other field 0. Record `struct ciuki_security_path_check` (pack 4):

| Offset | Field | In/out | Meaning |
| --- | --- | --- | --- |
| 0 | `version` | in | `CIUKI_SECURITY_PATH_CHECK_VERSION` (1) |
| 4 | `size` | in | 400 |
| 8 | `access` | in | `CIUKI_PATH_ACCESS_*` wanted on the object (READ 1, EXEC 2, TRAVERSE 4, WRITE 8, ADD 16, REMOVE 32, RENAME 64, META 128; the kernel's POLICY_* values) |
| 12 | `parent_access` | in | the same bits wanted on its parent directory (0: none) |
| 16 | `uid` | in | the account to evaluate as (the broker passes ACCOUNTS' committed record) |
| 20 | `group_count` | in | 1..8 |
| 24 | `groups[8]` | in | its groups (unused entries 0) |
| 56 | `flags` | in | `CIUKI_PATH_CHECK_MISSING` (1): a missing leaf answers kind 0 (its parent must exist) |
| 60 | `kind` | out | 0 absent, 1 file, 2 directory |
| 64 | `result` | out | 0 granted, or the negative errno the operation would get as that account (EACCES, EROFS, ENOENT, ENOTDIR, ...) |
| 68 | `profile_uid` | out | the uid whose private profile holds the object, `CIUKI_UID_INVALID` for none |
| 72 | `object[32]` | out | identity of the object (zero when absent) |
| 104 | `parent[32]` | out | identity of its parent directory |
| 136 | `path[260]` | in | absolute native path on the system volume, NUL-terminated (`/WINDOWS/...`) |
| 396 | `reserved` | in | 0 |

Identity = SHA-256 over the OWNER object proof (`owner_object_proof`: volume serial, partition start, the
directory's first cluster or the file's namespace slot) plus the entry's first cluster, creation date/time/tenths
and directory bit. It is stable while the object exists and changes when a name is deleted and created again (a
new allocation or birth stamp); it is a replacement detector for SYSTEM services, not an ownership credential
(owner.c). The walk is the production one (`px_resolve_as_locked` as a transient subject holding the given
credential, the same `px_policy_check_locked`), so 8.3 aliases, case and the layout-1 views resolve exactly as
for a program of that account. Implementation: `src/kernel/proc/security.c` (validation, role, transient
subject), `src/kernel/proc/posixpath.c` `px_path_check` (walk, checks, identities).
ABI rows: `abi.h` (define, flags, record one field per line, size assert), `tests/host/abi_layout_test.c`
(every field offset and the size), `scripts/gen_api_reference.py` regenerated.

Broker use (`rw_fs.check`, production binding `apps/registry/restart_kernel.c` on CiukiOS; the host tests bind a
fake that resolves a fixed alias table the way the kernel does, and the kernel-side test proves the alias case on
the real FAT/VFS). For each job, as the initiator's current account record:

| Job | Object access | Parent access | Also refused |
| --- | --- | --- | --- |
| DELETE src | REMOVE | — | another user's profile (`profile_uid`) |
| RMDIR dir | REMOVE | — | idem; fixed shell folders (`rw_allowed`) |
| RENAME src→dst | src RENAME; existing dst REMOVE | dst parent ADD | idem; `src` and `dst` the same object (identity) |
| RETIRE | as RENAME on the two fixed names | | |
| LAUNCH exe | READ+EXEC | — | — |

Checked at admission (refused lines/values are recorded and not admitted) and again at apply/replay (a refusal
then cancels the job with a record). A missing `check` binding refuses every file and launch job (fail closed).

### Finding 2 (P1): no raw *Once execution by G21 in a secured session; unadmitted inputs in the notice

Round 3 already removed HKLM RunServicesOnce/RunOnce (sources 0, 2) from G21 in a logon session. Round 4: HKCU
RunOnce (source 3) too — all one-shot queues of a logon session go only through admission/replay (lead's
round 4 item 1 supersedes round 3's "HKCU RunOnce stays as G21 does it"). The user's raw HKCU RunOnce values are
admitted into `personal.v2` at the logon's boot check (`RB_RESTART_ADMIT` flag `RB_ADMIT_LOGON` 0x20: personal
only, once per logon session — the journal header records the boot and session of the last logon admission) and
at the session's restart/shut down (as before). `desk_restart_journal_notice` also counts `inputs` (unadmitted
HKLM values, not only WININIT): a standard user gets the information notice, an administrator the approval
question, whose APPROVE admits those values (unchanged).

### Finding 3 (P1): HANDED until an authenticated, job-specific acknowledgement

`rj_replay` of a launch job stops at HANDED (sealed before the reply); it no longer seals COMPLETE. The NEXT
reply carries the job id. New private operation **`RB_RESTART_DONE` = 51** (next free after
`RB_RESTART_RECONCILE`=50): the same DESKTOP link that received the hand-off (the engine keeps, per link slot, the
retained lease, job id and scope of its one outstanding hand-off) reports `1` finished (synchronous phases: the
child exited; personal phase: the child started) or `2` the launch failed (with the Win32 error); `rj_acknowledge`
then seals COMPLETE or CANCELLED (launch failed: the value was consumed before the launch, as Windows deletes a
RunOnce value before running it). Any other link, job or scope is refused (EACCES/EINVAL). A disconnect, a
broker restart or a desktop crash leaves the job HANDED: uncertain, kept by `rj_compact`, asked at the
initiator's next logon (round 3 reconciliation). A consumed value (CONSUME: no process) completes at once.

### Finding 4 (P1): one resolver, bound executable handed separately

New shared module `src/shared/w32_image_search.h` (MIT, header-only, no libc): `w32_command_image` (the first
token, kernel32's rule) and `w32_image_next` (the kernel's candidate order: native extension-less name, `.exe`
appended, explicit path only, else the application directory, the current directory, `C:\WINDOWS\SYSTEM`,
`C:\WINDOWS`, each `PATH` entry; a candidate whose open fails other than ENOENT/ENOTDIR ends the search). The
kernel's `executable()` and kernel32's `CreateProcessA` use it; the broker resolves with the RunOnce launcher's
context (application directory `/System/Win32`, current directory the job's `cwd`, `PATH=/Programs`). Only a
resolved command (HASHED, or produced by an earlier WININIT line) is ever handed; an unresolved/absent one is
admitted (the value is consumed, as Windows deletes it before `CreateProcess` fails) and cancelled at replay with
`result=unresolved` (never handed). The NEXT reply hands the bound executable (Win32 spelling) separately; the
desktop passes it to `runonce.exe` in `CIUKI_RUNONCE_IMAGE`, which removes the variable and calls
`CreateProcessA(image, command, …)` (no search). The broker re-checks the executable's content hash and identity
immediately before the hand-off.

### Finding 5 (P1): stable object and mount identities for file jobs

Proof bytes 44..75 of a FILE job hold `D` = SHA-256 over the source identity, the target parent identity and the
target identity (zero when the target was absent); PROGRAM jobs hold the executable identity's digest. The
identities come from the kernel check (they include the volume serial and partition start: the mount). At
apply, `D` is recomputed from fresh checks: a changed source, a replaced or newly created target, or a
replaced directory cancels the job with a record (`result=replaced`). Crash recovery (APPLY_REQUIRED) still
recognizes a finished move (source absent, target holds the admitted content). RMDIR binds the directory identity.

### Finding 6 (P1): atomic checked replacement

`px_rename` calls `rename()` only (atomic replacement, see sources); the unlink is gone. Identical source/target
objects (identity equal, aliases included) are refused at admission and cancelled at apply before any mutation.

### Finding 7 (P1): source consumption pending blocks replay and G21

Record flag `RW_JOB_CONSUMING` (bytes 108..111): admission seals the jobs with it, deletes the values and
commits the hive, then seals the flag clear. A failed deletion/commit leaves it set: the job is not replayed, not
counted runnable, STATUS/NEXT retry the deletion first and return its error (no longer discarded). G21 never runs
raw *Once in a logon session (finding 2), so a leftover value cannot run twice.

### Finding 8 (P2): boot/authentication epochs

Records gain `hold_boot` (bytes 100..103) and `hold_session` (104..107). The engine takes the kernel boot counter
at start (`rw_init`, `boot_identity()`); 0 (unknown) admits nothing and applies/hands nothing new (fail closed).
Machine jobs (file and program): eligible only when the current boot differs from `hold_boot` (admission and
APPROVE record the current boot: "completed the next time CiukiOS restarts"); a REGISTRY or DESKTOP restart in
the same boot changes nothing. APPLY_REQUIRED jobs (eligible earlier, interrupted) are recovered. Personal jobs:
eligible in a logon session other than (`hold_boot`, `hold_session`) — a fresh logon of the same uid, in this or
a later boot; the logon admission records session 0 (eligible in that logon). A re-queued "run again" job has
hold 0 (the initiator's explicit answer in the current session). Session ids are compared only to exclude the
admitting session, never as credentials.

### Finding 9 (P2): generation-aware reconciliation

Admission records the hive's committed sequence (machine `hive[0]`, personal the user's mounted hive) as
`registry_generation`. Reconciliation acts only on CONSUMING jobs (interrupted consumptions) and deletes a value
with the recorded identity only while the hive's committed sequence still equals that generation; a later commit
already persisted the in-memory deletion made in the same broker step, so a matching value is a new one and is
left alone (the flag is cleared).

### Finding 10 (P2): deleted initiators

`rj_maintain` and `rj_cancel_deleted` check every non-final job, program jobs included: a deleted account
(ACCOUNTS ESRCH) cancels them durably (the record keeps the retired uid as evidence); a disabled or demoted
account keeps them held. APPROVE no longer re-queues a deleted initiator's work.

### Findings 11-12 (P2): bounds

A REG_SZ/REG_EXPAND_SZ value that is not valid UTF-16 or does not fit `RW_COMMAND` is refused and recorded
(`reason=invalid-string` / `too-long`), kept in the hive, counted as refused. More than 64 RunOnceEx sections, or
a key path that does not fit, refuses the whole admission before persistence (`result=overflow`).

### Finding 13 (P2): HKCU RunOnce after Run/StartUp, asynchronous

NEXT action 1 hands machine jobs only (synchronous, before G21 as before); new NEXT action 3 hands the
caller's personal jobs. The desktop starts the personal phase after the G21 worker has started Run/StartUp,
launches each personal job without waiting for it (acknowledged as started) and asks for the next. STATUS
reports personal jobs separately (bytes 24..27).

### Tests

`tests/host/security/restart_work_test.c` new mode `review4` (production broker, journals, engine and desktop
driver): one case per finding, each failing on the round 3 sources; kernel: `tests/host/security/
file_enforcement_test.c` (H04, real FAT/VFS/policy) `px_path_check` cases including an 8.3 alias of
`SYSTEM.CRG.0`; shared resolver: a host unit test against the kernel's previous order; desktop: startup/shell
tests for G21 and the notice.

### Round 4 implementation notes (after the plan)

- Kernel identity (finding 5): the kernel folds the OWNER object proof with the first cluster,
  creation stamp, directory bit and volume serial (XOR into bytes 16..29) instead of hashing them:
  the identity is compared for equality only and not every kernel harness links a hash library.
  When the account's own walk is refused (EACCES: e.g. an 8.3 alias of a hive slot), kind,
  identities and `profile_uid` are reported from the REGISTRY caller's walk while `result` stays
  EACCES (the kernel test proves the alias `SYSTEM~1.0` is the same object as `SYSTEM.CRG.0`).
  uid 0 and `CIUKI_UID_INVALID` are refused (the call evaluates an account, never SYSTEM).
- Operation numbers: kernel security operation 23 (`CIUKI_SECURITY_PATH_CHECK`; the integration
  head's highest was `CIUKI_SECURITY_SERVICE_FILE`=22; the local `main` ref predates operations
  16-22); private REGISTRY operation 51 (`RB_RESTART_DONE`, after `RB_RESTART_RECONCILE`=50) and
  the ADMIT flag `RB_ADMIT_LOGON` 0x20. No syscall or message number changed.
- The bound image is handed to `runonce.exe` in `CIUKI_RUNONCE_IMAGE`; the launcher removes it and
  calls `CreateProcessA(image, command, ...)`. The driver's `launch_image` hook lives in its state
  (`struct desk_restart`), not in the ops record, so the positional ops initializers of the existing
  fixtures stay valid (round 2's `secured` precedent).
- A program job's `target` string holds the bound image as CreateProcess opens it (a Win32
  spelling, or a builtin native name); the journal accepts a printable string there instead of a
  canonical native path. Its `executable` stays the native path the kernel checks.
- An image on another drive (`D:\SETUP.EXE`, a CD) cannot be bound to stable, checkable content:
  such a command is admitted (its value consumed, as Windows deletes it before running) and never
  handed (`result=unresolved`). Decision for the lead (report).
- A consumed value (`dll|function` RunOnceEx entry, non-string value) completes at once, so it can
  no longer become an uncertain hand-off; the round 3 silent settling stays for old evidence.
- A hand-off a live link still holds is neither listed as uncertain nor reconcilable (EBUSY).
- "No" on an uncertain personal job: the machine replay finds nothing, then the personal phase
  (armed by the answer) runs it.
- Without the kernel boot counter (0) the broker admits nothing (ADMIT/APPROVE EAGAIN, inputs stay
  pending) and nothing held becomes eligible (fail closed).
- `rb_remove_values` with no value commits the hive: the reconciliation of a removal whose commit
  failed.
- Tests: `tests/host/security/restart_review4_test.c` (13 cases, one process each) was also built
  against the round 3 sources (`git show eee72e96a` of `apps/registry/{restart,restart_work}.{c,h}`,
  `broker.c`, `apps/desktop/win32_restart.{c,h}`, `sdk/private/registry_protocol.h`): 0/13 pass
  there, each at its finding's check (report, verification table); 13/13 pass on round 4. The
  shared fixture `restart_fixture.inc` fakes the kernel path check with a fixed 8.3 alias table that
  its fs wrapper also resolves for every production POSIX operation, as the CiukiOS VFS does.

## Round 5 plan (lead decisions on round 4, 2026-11-24 06:00): D1-D12

Written before the code (2026-11-24 06:15 CET). Input: `build/codex/review-round4.md` (second
design-conformance review of round 4, `30f89bb2c`: defects D1-D12). Each defect gets a host test
that fails on `30f89bb2c` and passes after its fix; the broker/desktop cases are one process each in
the new `tests/host/security/restart_review5_test.c` (built once against `git show 30f89bb2c:` of the
touched broker/desktop sources as the baseline), the kernel halves are in the kernel harnesses.

### Primary sources (beyond those of rounds 2-4)

- Microsoft Learn, [CreateProcessA](https://learn.microsoft.com/en-us/windows/win32/api/processthreadsapi/nf-processthreadsapi-createprocessa),
  `lpApplicationName`: "The string can specify the full path and file name of the module to execute
  or it can specify a partial name. In the case of a partial name, the function uses the current drive
  and current directory to complete the specification. The function will not use the search path.
  This parameter must include the file name extension; no default extension is assumed." (D9)
- Wine 10.0 `dlls/kernelbase/process.c`: `CreateProcessInternalW` passes a non-NULL `app_name` through
  unchanged (no `get_file_name` search); with `app_name` NULL, `get_file_name` tries the command line
  word by word and, when the module was not the first word, "build[s] a new command-line with quotes"
  (`L"\"%s\"%s"`, the module then the rest). (D8, D9)
- Wine 10.0 `programs/wineboot/wineboot.c:24-42,1927-1932`: HKCU RunOnce after the startup folders. (D12)
- Microsoft, code page 1252 (`bestfit1252.txt` / the Unicode consortium's `CP1252.TXT`, the table
  `w32_acp_utf8` already uses): the A API's characters; Windows 98 keeps registry strings in the ANSI
  code page, so a RunOnce command is an ANSI string that `CreateProcessA` receives byte for byte. (D7)
- CiukiOS: `sdk/win32/services/start.c` (`unicode(...,0)`, `environment_emit`): a PE process's command
  line and environment are decoded from the ANSI code page, `sdk/win32/kernel32/text.c k32_path`
  converts an A path from CP1252 to UTF-8 — the RunOnce launcher therefore receives CP1252 bytes.

### D1 (P1): the account's own namespace, one physical binding

Kernel (call 101 op 23, record version 2, see ABI rows): the transient subject receives the
account's committed profile without a session (`security_remote_profile`: OWNER's committed record
on a native-layout volume, `/Windows/Profiles/u<hex>` on layout 0; none committed: refused, result
EACCES). `native_layout_map` takes a transient subject's profile through the new
`security_subject_home` (session subjects unchanged), so session views (`/Windows/TEMP ->
{profile}/AppData/Local/Temp`) resolve for the account exactly as in its session. The call returns the
**physical** path the kernel walked (the entry chain from the volume root; for a missing leaf the
parent's chain and the leaf), verified to resolve to the same object both as the account and as the
REGISTRY caller (else result ESTALE, no metadata).
Broker: the admission resolver asks the kernel, as the initiating account, for every candidate
(`check_as(..., MISSING)` gives kind and physical path), so an HKCU command naming
`C:\WINDOWS\TEMP\resume.exe` finds the user's private Temp. Hashing, mutation and launch use the
physical path of that check (SYSTEM never re-resolves a logical name); the handed image is the
physical path's Win32 spelling; the job's executable is the physical native path.

### D2 (P1): persistent, non-reused object incarnation — kernel restart pins

FAT has no per-object generation: slot, first cluster and creation stamp are reusable/settable. The
incarnation becomes a **kernel pin** held from admission to apply, plus a chain across restarts:

- op 23 flags `PIN` / `PIN_PARENT`: a granted object (and its parent directory) is pinned in the
  kernel's pin table (volume, parent cluster, slot, first cluster; 256 entries). While pinned, a
  namespace transaction that removes, renames or replaces that slot (`vfs_fat_transaction_locked`:
  REMOVE, RENAME, RENAME_REPLACE; DeleteFile's deferred deletion is refused at request time) fails
  with EBUSY (ERROR_SHARING_VIOLATION) for every caller but the REGISTRY service; when REGISTRY
  itself removes or renames a pinned slot, the pin goes with it.
- Output `state`: `OBJECT_PINNED`/`PARENT_PINNED` (the slot was pinned before this call),
  `OBJECT_TOUCHED`/`PARENT_TOUCHED` (the slot was removed or renamed since the volume was mounted:
  a boot-lifetime bit set of slots, set by every REMOVE/RENAME/RENAME_REPLACE).
- New op 24 `CIUKI_SECURITY_PATH_PINS` (REGISTRY only): `BEGIN` starts a marking generation,
  `COMMIT` releases every pin not marked (op 23 `PIN`) since `BEGIN`. The broker re-marks the
  objects of all non-final file jobs and commits: no counts, no leaks after a crash.
- Continuity per job (proof bytes 76..79 = the boot in which its objects were last pinned, `P`):
  `P` = this boot: every object must have been pinned before (fence continuous); `P` = this boot - 1:
  every object must be untouched since mount, then it is pinned and `P` becomes this boot (re-pin at
  the REGISTRY boot step, before maintenance); anything else (a boot without the boot step, unknown
  boot, a job never pinned) cancels the job (`result=unpinned`). Identity digests are still compared.
- Admission pins every bound object (source, existing target, target parent, RMDIR directory) at
  its check; an object that cannot be pinned refuses the line. WININIT.INI itself is bound by its
  content hash (the RETIRE job) and not pinned. Program images are bound by content hash and
  re-checked immediately before the hand-off (not pinned: CiukiOS Update must stay able to replace
  system programs).
- Kernel identities fail closed: a missing OWNER object proof answers EIO with no metadata.
- Amended by fx-inuse round 2 (2026-11-28, `docs/validation/fx-inuse.md`): the pin is keyed on
  the object. It also records the creation stamp and directory bit and fences the slot only while
  the slot still names that object (first cluster, creation stamp, directory bit). A pin left on a
  slot that now holds another entry blocks nothing, and any allowed change of that slot drops it.
  `OBJECT_PINNED`/`PARENT_PINNED` mean that object is pinned. A defragmentation step carries the
  pins of the chains it relocates (the object's first cluster, a child's parent cluster).
- Amended by fx-inuse round 3 (2026-11-29, lead decisions; `docs/validation/fx-inuse.md` section
  "Round 3"): defragmentation no longer relocates pinned objects. A pinned file, and every
  directory tree that holds a pinned folder or the folder of a pinned entry, stay where they are
  (as OWNER-proof folders already did), so the identity a pending job bound survives a
  defragmentation. The native layout migration carries the pin of an object it relocates to the
  object's new slot (the object keeps its first cluster and creation stamp).

### D3 (P1): per-entry consumption receipts in the same hive

Admission removes its moved values and writes, in the same in-memory batch, one receipt value per
job under `HKLM\Software\CiukiOS\Restart\Receipts` (machine) or `HKCU\Software\CiukiOS\Restart\
Receipts` (personal): name = scope and job id, data = the value identity. All receipts are added
before any value is removed (a failure removes the receipts again: nothing changed); then one commit.
Reconciliation of a CONSUMING job: pending in-memory changes are committed first; a receipt present
means the removal is durable (CONSUMING cleared; a value written again stays); no receipt and the
value present means it was never removed (it is removed with a receipt and committed); no receipt
and no value: consumed elsewhere (cleared). The hive sequence is no longer used as proof. Receipts of
jobs no longer CONSUMING are removed at the next reconciliation.

### D4 (P2): decision-only results

op 23 reports kind, identities, profile, physical path and pin state only when `result` is 0; the
privileged fallback walk is removed.

### D5 (P2): full job identity for outstanding hand-offs

The per-link outstanding record holds scope, owner uid (personal), job id and the link's lease;
`uncertain` and `op_reconcile` match all of them, so a live machine job 1 or another user's personal
job 1 no longer hides an uncertain personal job 1.

### D6 (P2): acknowledgement kept until a durable answer

Desktop: the job id stays until the broker answered DONE; busy/memory/write-fault answers are retried
(bounded); a broken link (indeterminate) drops the local state and asks the uncertain-job question
(reconciliation); after the retry bound the desktop sends `DONE` result 3 (abandon: the broker
releases the outstanding hand-off, which stays HANDED and is asked about). Broker: a repeated DONE
identical to the last committed one on the same link answers 0 (idempotent).

### D7 (P1): one encoding boundary (CP1252)

The journal keeps UTF-8 (all strings, the UI question); the hand-off to the RunOnce launcher (an
A-API program) carries CP1252: the broker converts the command and the bound image at NEXT. Admission
refuses (and keeps) a value whose command or image is not representable in CP1252
(`reason=not-ansi`), so the hand-off conversion is lossless.

### D8 (P2): NULL-application command-line normalisation kept

The broker records the module boundary its resolver used; when the module was found after a word
split of an unquoted command, the handed command is `"<module>"<rest>` exactly as kernel32's
NULL-application path and Wine's `get_file_name` build it (shared helper `w32_command_quote` in
`src/shared/w32_image_search.h`, used by kernel32 too).

### D9 (P2): explicit lpApplicationName mode

kernel32 sets `W32_SPAWN_EXPLICIT_IMAGE` (handle_flags bit 5, kernel-private like the std map) when
`lpApplicationName` is not NULL; the kernel then opens exactly that name, relative to the caller's
current directory, with no default extension and no search (`w32_image_begin_exact`).

### D10 (P2): unknown boot first, legacy holds migrated

`rj_eligible` returns 0 for an unknown boot before anything else. A "run again" re-queue carries the
new flag `RJ_FLAG_RUN_AGAIN` (eligible without a hold); a PREPARED record with hold 0/0 and no flag
is legacy (rounds 2-3) and is migrated when its journal opens: machine -> held to the next start
(`hold_boot` = this boot), personal -> held to the next logon session; flag `RJ_FLAG_MIGRATED` keeps
the evidence.

### D11 (P2): personal journals of deleted accounts

The machine journal keeps one index record (kind 3, `RJ_INDEX`) per account with a personal journal
holding non-final work: uid and the profile path recorded from the authenticated caller at
admission. The REGISTRY boot step (account-retirement maintenance) looks every indexed account up:
deleted (ACCOUNTS ESRCH) -> `rj_cancel_deleted` on the personal journal at the recorded (retired,
never reassigned) profile; the records stay CANCELLED under the retired uid; the index record
completes. An existing account whose journal has no non-final job completes its index record.

### D12 (P2): the personal phase waits for an active startup pass

`desk_restart_personal_due(done, skip, started, completed, now, since)` (win32_restart.c): an active
pass (`started > completed`) always waits; done + Shift or a finished pass -> due; the gate never
started a pass -> due once the gate is done or after the 60 s fallback. `startup.c` counts started
workers (`desk_startup_started`).

### ABI rows (call 101)

`CIUKI_SECURITY_PATH_CHECK` stays operation 23, record version 2 (version 1 answers EOPNOTSUPP:
never released, rounds 4 only):

| Offset | Field | In/out | Meaning |
| --- | --- | --- | --- |
| 0..395 | as version 1 | | `version` 2, `size` 672; `flags`: `MISSING` 1, `PIN` 2, `PIN_PARENT` 4 |
| 396 | `state` | out | `CIUKI_PATH_STATE_OBJECT_PINNED` 1, `_PARENT_PINNED` 2, `_OBJECT_TOUCHED` 4, `_PARENT_TOUCHED` 8 |
| 400 | `reserved` | in | 0 |
| 404 | `physical[268]` | out | the physical path walked, NUL-terminated; empty unless `result` is 0 |

New operation 24 `CIUKI_SECURITY_PATH_PINS` (next free after 23), record `struct
ciuki_security_path_pins` (16 bytes): `version` 1, `size` 16, `action` (`BEGIN` 1, `COMMIT` 2),
`count` (out: pins held). REGISTRY role only (EPERM otherwise).
`W32_SPAWN_EXPLICIT_IMAGE` = 0x20 in `struct ciuki_w32_spawn_args.handle_flags` (`w32_core.h`).
No syscall or message number changes.

### Round 5 implementation notes (after the plan)

- Kernel identities: a volume root (a mountpoint) has no OWNER proof; it gets a fixed per-volume
  identity (`ROOT`, drive, volume serial) — a root is never removed or replaced. Every other object
  without a proof answers EIO (D2: fail closed).
- Physical path of a missing leaf: the parent's entry chain and the leaf. The verification walks it
  as the account and as the REGISTRY caller (its own subject); a different object -> ESTALE.
- The fence sits in `vfs_fat_transaction_locked`, the common choke point of the native namespace and
  the legacy VFS tables (H04: a user's `vfs_delete` of a pinned file is refused); the caller is
  looked at only when a slot is pinned. DeleteFile's deferred deletion is refused at request time
  (EBUSY), never left delete-pending. A REGISTRY removal/rename of a pinned slot drops the pin and,
  like every allowed removal/rename, marks the slot touched (three bits of a 65,536-bit set keyed by
  volume serial, parent cluster and slot; a false positive only cancels a job).
- File jobs carry `RW_PROOF_PINNED` (64) and the pinned boot in proof bytes 76..79. Rounds 2-4 file
  jobs (no flag) are cancelled at the boot step with `result=unpinned` (dev images only). Program
  images are not pinned (content hash and kernel check right before the hand-off).
- D3 receipts: key `Software\CiukiOS\Restart\Receipts` of the hive holding the values (HKLM or the
  user's branch), value name = job id (decimal), REG_BINARY = the value identity. Reconciliation
  first commits pending in-memory changes (`rb_registry_step` with no change).
- D5: the outstanding record holds the link's generation (`rb_link.id`, never reused) instead of
  relying on the lease: a reconnecting desktop can reuse slot and lease, and round 4 then answered
  EBUSY to its first NEXT and hid unrelated jobs.
- D6: 150 retries (about 3 s at the driver's 20 ms cadence) of busy/memory/write-fault answers, then
  DONE 3 (`RB_DONE_ABANDON`); 1062/6 are indeterminate (the link is gone), 87/5 final. The desktop
  re-collects the uncertain-job question when the driver reports one (`restart_uncertain_poll`).
- D7: admission refuses and keeps `reason=not-ansi`; the replay checks the conversion again before
  HANDED is sealed, so the hand-off's conversion cannot fail.
- D9: `ShellExecuteExA` now passes a NULL `lpApplicationName` (its command's first token is
  searched), as Wine's `SHELL_ExecuteW` does: a non-NULL one is no longer searched by kernel32.
- D10: migration runs at the machine journal's boot step and when a personal journal is opened for
  its owner's session. D11: index records are created at a personal admission and handled by the
  boot step (deleted -> cancelled; nothing open -> completed).
- Adaptations of the round 2-4 suites (all rerun): `restart_review4_test.c` case 3 (a repeated
  committed acknowledgement is idempotent, D6), case 5 (the replacements happen between the
  machine's restart and the boot step: in the admission's boot they are fenced, D2);
  `restart_fixture.inc` identities are physical-path based (the worst case of FAT reuse), its fake
  kernel models views, physical paths, pins and touched slots; `restart_work_test.c` engine mode
  counts the index record and the receipt-based reconcile line; `win32_broker_test.c` admits with
  an admission epoch and sets a known boot (D10).
- Numbers: call 101 operation 24 `CIUKI_SECURITY_PATH_PINS` (next free after 23); op 23's record
  version 2 (672 bytes); `W32_SPAWN_EXPLICIT_IMAGE` 0x20 (`w32_core.h`, kernel32-private transport,
  outside the `abi.h` layout dump like `W32_SPAWN_STD_MAP`); DONE argument 3 (`RB_DONE_ABANDON`). No
  syscall or message number changed.

## Round 6 (lead decisions on round 5, 2026-11-24 11:30): the third review's remaining points

Written 2026-11-24 11:30-12:30 CET. Input: `build/codex/review-round5.md` (third design-conformance review of
`d54b507a7`: D1, D4, D8, D10, D12 closed; D2, D3, D5, D6, D7, D9, D11 partial; items 1-9). Each item gets a host
test that fails on `d54b507a7` and passes after its fix: the broker/registry cases are one process each in the new
`tests/host/security/restart_review6_test.c` (built once against `git archive d54b507a7` of the production sources
as the baseline); the kernel halves are in the kernel harnesses (H04 `file_enforcement_test.c`, `kernel_core_test.c`),
built against `d54b507a7`'s `posixpath.c` / `win32/process.c` for the baseline.

### Primary sources (beyond those of rounds 2-5)

- Microsoft Learn, [CreateProcessA](https://learn.microsoft.com/en-us/windows/win32/api/processthreadsapi/nf-processthreadsapi-createprocessa),
  `lpApplicationName`: "In the case of a partial name, the function uses the current drive and current directory to
  complete the specification. The function will not use the search path. This parameter must include the file name
  extension; no default extension is assumed." (item 9)
- Wine 10.0 [`dlls/kernelbase/process.c`](https://raw.githubusercontent.com/wine-mirror/wine/wine-10.0/dlls/kernelbase/process.c)
  `CreateProcessInternalW`: `get_file_name` is called only in the `else` branch (`app_name` NULL); a non-NULL
  `app_name` is used as given. (item 9)
- Microsoft Learn, [RegReplaceKeyA](https://learn.microsoft.com/en-us/windows/win32/api/winreg/nf-winreg-regreplacekeya):
  "Replaces the file backing a registry key and all its subkeys with another file, so that when the system is next
  started, the key and subkeys will have the values stored in the new file"; the caller needs SE_RESTORE_NAME and
  SE_BACKUP_NAME (NT). (item 4: a whole-hive replacement is a client path into the receipts' hive)
- Microsoft Learn, [RegDeleteKeyA](https://learn.microsoft.com/en-us/windows/win32/api/winreg/nf-winreg-regdeletekeya):
  "The function opens the subkey with the DELETE access right" and "The access rights of this key do not affect the
  delete operation"; CiukiOS's DELETE_KEY takes the subkeys with it, as Windows 9x's RegDeleteKey does
  (`apps/w32srv/registry.c`, f5-20B). (item 4: an ancestor's deletion must be checked on the subtree, not on the
  handle)
- Windows 98 Resource Kit (`build/rskt/wrkappd_3.htm`, msbatch.inf `[RunOnce.BatchDelay]`): RunOnce entries are
  plain ANSI command lines (`regedit.exe /s`, `rundll.exe setupx.dll,...`) run at the next start. (item 8)

### Item 1 (P1, D2): an absent object has nothing to pin

Kernel `px_path_check`: with `MISSING`, an absent object (a new rename destination, a recovery source already
removed) is not pinned; `PIN_PARENT` still pins its directory. Before, `px_pin_mark(NULL)` answered EINVAL and the
broker refused every rename to a new destination and cancelled an interrupted move at the boot step. The fixture's
fake kernel already modelled the corrected rule (it tested `kind` before pinning); it now states it as the kernel's.

### Item 2 (P1, D2): the sweep only after a complete marking pass

`pin_sync` calls `CIUKI_SECURITY_PATH_PINS COMMIT` only when every non-final file job was visited without error;
after an account lookup, memory or journal-write error the pins stay as they were (logged `result=incomplete`) and
the next pass of the boot (a new BEGIN, a new generation) sweeps.

### Item 3 (P2, D2/op 23): one check's pins all or none

`px_pin_marks` validates both nodes and counts free entries before marking anything: ENOSPC or EINVAL leaves every
pin and every marking generation as it was. H04 fills the table to exactly one free entry.

### Item 4 (P2, D3): the receipts are the broker's alone

`WR_RESERVED_RESTART` (`Software\CiukiOS\Restart`, `apps/w32srv/registry.h`) below HKLM and below every user branch
of HKU (not in RegLoadKey hives): `wr_key_policy` refuses write access at or below it for every caller (any server
mode, administrators included), so OPEN/CREATE with write access, SET, DELETE_VALUE and CREATE of a missing
component answer 5; DELETE_KEY refuses a key whose subtree holds a reserved key (the tree and a mount's stash).
Reading stays open. RegReplaceKey of HKLM: `wr_hive_pending` drops the image's reserved subtree and keeps the live
one (values included), so a replacement can neither drop nor forge a receipt. Registry Checker and System Backup
restores are consistent snapshots the broker captured itself (receipts and values from the same instant) and are
not changed. The broker's own maintenance (`consume_step`, `receipt_key`) writes through `wr_put`/`wr_add_key`,
which take no policy. Receipts stay in the hive of the values (one atomic commit, round 5).

### Item 5 (P2, D5): link ids never reused in the process

`rb_connect` takes link ids from a process-lifetime counter (`rb_link_ids`, broker.c) instead of the broker's own
`high_id` (reset by `rb_init`); the REGISTRY service's fault path (main.c: `rb_server_destroy`, `rb_server_init` on
the same object, the restart engine kept) therefore never gives a new link the id of a dead link whose outstanding
hand-off it would inherit. The engine's outstanding records of dead links are inert (never matched again); the
HANDED job is listed by UNCERTAIN.

### Item 6 (P2, D6): machine-journal write faults

`rj_reload` (restart.c) reads the durable journal back through the store (whose recovery finishes a marked intent
and discards an unmarked one) and replaces the in-memory copy, clearing `faulted`. The engine reloads a faulted
machine journal before serving any RB_RESTART request (EIO while it cannot be read: the desktop retries), at the
next `rw_boot` attempt, and right after a failed acknowledgement; `op_done` then answers from the durable state: the
outcome already durable -> 0 (the failed write took effect, or an earlier attempt did; personal journals the same
way), still HANDED -> the error (retried; DONE 3 releases it and it is asked about).

### Item 7 (P2, D11): index before publication, repair at boot

`admit_personal` writes the machine journal's index record (`index_ensure`: `rj_index_put`, one compaction on
ENOSPC) before the personal admission seals anything; an index that cannot be written refuses the personal
admission (`reason=index`, the values stay in the hive, the count is reported as refused, a logon admission returns
the error). A crash between the two writes leaves an index without work, completed by the next boot step.
`index_repair` (every boot step, before account-retirement maintenance): each personal journal under
`/Windows/Profiles` and `/CiukiOS/Users` with non-final work and no active index record gets one (rounds 2-4
journals, and any a fault left unindexed); unreadable or unindexable journals are logged, the boot step goes on.

### Item 8 (P2, D7): CP1252 before resolution

`stage_values` checks the command's CP1252 representability before image resolution and admission, for unresolved
commands too (`reason=not-ansi`, refused and kept); the bound image's spelling and the quoted command are checked
again as before.

### Item 9 (P2, D9): explicit mode and the virtual interpreter

With `W32_SPAWN_EXPLICIT_IMAGE`, the DOS-shell fallback applies only when the explicit name, completed in the
caller's current directory, is the interpreter's documented identity: Windows 98's `C:\WINDOWS\COMMAND.COM` or the
COMSPEC CiukiOS publishes to Win32 programs, `C:\WINDOWS\COMMAND\COMMAND.COM` (`spawn.c credential_environment`,
`sdk/win32/services/start.c`), neither of which has a native file. Any other missing explicit name keeps the open's
error (`C:\missing\COMMAND.COM`: error 2). Searched (NULL `lpApplicationName`) names are unchanged.

### Numbers

No new syscall, operation, message or record: call 101 operation 23's semantics are narrowed (abi.h comment), and
`rj_reload`, `wr_reserved_key`, `WR_RESERVED_RESTART` are private broker/w32srv interfaces.

## Round 7 (lead, 2026-11-24 17:55): the fourth review's three defects, on the merged tree

Written 2026-11-24 17:46-18:50 CET. Input: the fourth Codex design-conformance review of `b3163d15c`
(`build/lead-scratch/beta-img53L-review-123107-3827357.md` in the main tree: items 1-3, 5, 6, 8, 9 closed; items 4
and 7 partial; three P2 defects). The work runs on the lead's in-progress merge of `wt/beta-img53L` (1059aff48) into
this worktree; its one conflict (`tests/host/win32/test_kernel_core.py`) keeps both sides' assertions (fx-instacc
round 6's `CreateProcess lpApplicationName` line and fx-scperf round 3's `LEASE_COVER` line). Each defect has a case in
the new `tests/host/security/restart_review7_test.c` (one process per case on the shared fixture), built unchanged
against `git archive b3163d15c` of the production sources as the baseline: 0/5 pass there, 5/5 here.

### Primary sources (beyond those of rounds 2-6)

- Microsoft Learn, [Registry element size limits](https://learn.microsoft.com/en-us/windows/win32/sysinfo/registry-element-size-limits)
  (updated 2025-03-11): "Tree | A registry tree can be 512 levels deep. You can create up to 32 levels at a time
  through a single registry API call." (item 3: keys far deeper than 64 levels are ordinary registry state; the
  test creates them at most 30 new levels per call)
- Microsoft Learn, [RegReplaceKeyA](https://learn.microsoft.com/en-us/windows/win32/api/winreg/nf-winreg-regreplacekeya):
  "Replaces the file backing a registry key and all its subkeys with another file, so that when the system is next
  started, the key and subkeys will have the values stored in the new file"; Remarks: "The file specified by the
  lpNewFile parameter remains open until the system is restarted." (item 1: the replacement is a start-time
  operation; a start that cannot apply it keeps it, as the request's file is kept)
- Windows 98 Resource Kit, chapter 31 (`build/rskt/wrkc31_1.htm`): System.dat "contains all the hardware
  configuration, Plug and Play settings, and application settings" (item 1: HKLM's replacement replaces the whole
  machine hive, the restart receipts' hive included).
- Contract: `docs/design/user-security-contract.md` "Restart journals and deferred work (A1-8, sec-k06)", replay
  rules: "account deletion cancels jobs and retains evidence under retired uid" (item 2).

### Item 1 (P2, review item 4): RegReplaceKey of HKLM and the broker's subtree

Defect (`apps/w32srv/hive.inc` `hive_reserved_carry`, b3163d15c): the image's own `Software\CiukiOS\Restart` was freed
from the candidate without subtracting its text cost, and the caller adopted `c->hive[0].text` unless a live subtree
was carried; `serialise` then refused every HKLM commit (size mismatch). The combined candidate (image plus the live
subtree) was never checked against `W32R_TEXT` before the live machine keys were freed.

Fix: two steps. `hive_reserved_fit` drops the image's copy and recomputes the candidate's accounting with
`hive_text` whether or not a live subtree exists; with a live subtree it creates the two parent keys in the
candidate if missing (the limit lifted for them alone), sizes every live key and value at the place it will hang
(the subtree's root temporarily re-parented to compute exact escaped paths) and refuses when the combined total
exceeds `W32R_TEXT`. It changes the candidate only. `hive_reserved_move` then unlinks the live subtree, and
`wr_hive_pending` always sets `s->hive[0].text = hive_text(s, 0)` after the merge. Where the check runs:

- at RegReplaceKey (`hive_replace`, flags 1, machine hive): the image as the next start would apply it with the
  live subtree as it is now; over the limit -> 8 (ERROR_NOT_ENOUGH_MEMORY, the code an oversized image already
  gets), nothing recorded.
- at the start (`wr_hive_pending`): over the limit (the receipts grew after the request) -> logged
  `[win32] registry replace-record over the hive limit with the reserved subtree`, the live tree untouched, the
  record kept for the next start. Receipts are transient (the boot step removes those of jobs no longer CONSUMING),
  so the next start applies the replacement; an allocation failure keeps the record as before.

Tests: R7-1a (no live subtree, an image carrying a forged receipt: applied without it, HKLM commits after, the hive
loads again; b3163d15c: `replace commit-failed`, the next commit 8), R7-1b (an image within the limit that exceeds it
with the live receipts at the request: 8; b3163d15c: 0), R7-1c (accepted, then the receipts grow: refused at the start
with the live tree kept, applied at the following start; b3163d15c: the over-limit tree adopted, `commit-failed`,
text 4195114 > 4194304, the live tree lost). The near-limit hive is built at exactly `W32R_TEXT - 10` with one value
of at most 60100 bytes per key (a CREG key entry stays below 64 KiB, `sdk/libreg/winreg.inc` `creg_write`).

### Item 2 (P2, review item 7): a deleted account's unindexed journal under a full machine journal

Defect (`apps/registry/restart_work.c` `index_repair`, b3163d15c): a discovered personal journal without an active
index record was only indexed; with 64 non-final machine records `rj_compact` frees nothing, the repair logged
`unindexed`, account-retirement maintenance (`index_maintenance`, index records only) never visited it, and the boot
step still reached `ready=1`: a deleted account's work stayed PREPARED for good.

Fix: the repair looks the discovered journal's uid up (ACCOUNTS); a deleted account (ESRCH) has its journal retired
there, without an index record: `rj_cancel_deleted` (each job's uid looked up again) and the records stay CANCELLED
under the retired uid as evidence; logged `result=retired`. A failed retirement falls through to indexing so
maintenance retries it. A live account, or an ACCOUNTS error, is indexed as before; one that cannot be indexed is
found again by the next boot step's scan (personal work replays only in a fresh session of its own uid).

Test R7-2 (R7b + R7c together): Bob's legacy journal (index completed, as rounds 2-4 left it) kept out of sight while
Alice's 64 unresolved machine jobs fill the journal; with Bob alive the boot step keeps his job PREPARED (`unindexed`,
not cancelled); with Bob deleted the next boot step cancels it (CANCELLED 1, PREPARED 0) and the 64 machine jobs stay.
b3163d15c: `prepared=1 cancelled=0`.

### Item 3 (P2, review item 4): depth is not the reserved prefix

Defect (`apps/w32srv/registry.c` `wr_reserved_key`, b3163d15c): more than 64 ancestors answered "reserved", so an
ordinary key at depth 65 or more (wr_add_key admits 255) refused its owner's writes and `reserved_subtree` refused
the deletion of every ancestor of such a key.

Fix: the walk to the root keeps only the four keys nearest the root (a ring of four), whatever the depth, and
compares the real root-relative prefix (`Software\CiukiOS\Restart` below HKLM, below the user branch under HKU).

Test R7-3: Bob's HKCU and Alice's HKLM trees 70 levels deep (created at most 30 levels per call), one whose deep
components are named `Software\CiukiOS\Restart` (not at the root), and a deep tree already present in Bob's hive
(written by the broker as a restored hive brings it): created, written, deleted with their ancestor; beside them, deep
descendants (depth 74) of the reserved subtree in HKLM and Bob's branch stay refused (open for write, create below,
delete, delete of `Software\CiukiOS`: 5) and readable. b3163d15c: create 5, set 5, and the existing tree's ancestor
delete 5.

### Merged-tree findings outside the three defects

- `tests/host/win32/installers/host.c`: the installer host adapter's CreateProcessA asserted a non-NULL
  `lpApplicationName`; since round 5 (D9) `ShellExecuteExA` passes NULL as Wine's `SHELL_ExecuteW` does, so
  `test_installers` (2) and `test_hlfix` (2) aborted (not in rounds 5-6's suite list). The adapter now models
  kernel32's NULL mode (the command line's first token; a quoted name to its closing quote; an unquoted one tried at
  each space, shortest first; `.exe` appended to a name without an extension; Microsoft Learn CreateProcessA, Wine
  10.0 `kernelbase/process.c` `get_file_name`), the last error left unchanged by its probes.
- `scripts/test/installer_cases.py`: fx-cxaccfix2 (in the merge) changed `tests/suites/acc-installers.json` by hand
  (the Program Manager log at `C:\WINDOWS\Profiles\CiukiUser\AppData\Local\Temp\SHELLAUD.LOG`), so
  `test_installer_media.SuiteTests.test_suite_is_the_generated_one` failed (already on 1059aff48). The generator now
  emits exactly the committed suite; `config/native-layout-classes.json` carries the four rewritten generator lines'
  classification (the same `reference`/SYSTEM test-infrastructure group as the lines they replace).
- The restart review tests (rounds 4-7) leave a passing case's process with `exit()`, so LeakSanitizer checks each
  case (the forked cases used `_exit(0)`, which skipped it). All passed leak-free.

### Numbers

No new syscall, operation, message, record or public header: `hive_reserved_fit`/`hive_reserved_move` are private to
`apps/w32srv/hive.inc`; `wr_reserved_key` keeps its signature (`apps/w32srv/registry.h`).

## Round 9 (lead, 2026-11-24 20:10): acc-installer-restart on the upd12u image

Written 2026-11-24 20:04-20:50 CET. Evidence (read only): run `76379d87` of suite `acc-installers` on the canonical
image sha256 `161aa55a…ee057` built from `1f26524ed` (clean manifest). Step `restart-processed` failed on
`[console] [win32] restart runonce launch-failed value=87`; the second boot's step had already refused WININIT line 4
(`restart wininit line=4 result=refused error=-13`, `restart boot jobs=6 applied=2 held=0 cancelled=1 failed=0
deferred=0 programs=3 uncertain=0 waiting=0 kept=4`). Two independent defects, both first exercised on QEMU by this
run (rounds 2-8 entered the integration only with `1f26524ed`).

### Primary sources (beyond those of rounds 2-7)

- Microsoft Learn, [CreateProcessA](https://learn.microsoft.com/en-us/windows/win32/api/processthreadsapi/nf-processthreadsapi-createprocessa)
  (updated 2025-07-01), lpApplicationName: "The string can specify the full path and file name of the module to
  execute or it can specify a partial name. In the case of a partial name, the function uses the current drive and
  current directory to complete the specification. The function will not use the search path. This parameter must
  include the file name extension; no default extension is assumed." and "The *lpApplicationName* parameter can be
  NULL." A non-NULL application name is an ordinary call; ERROR_INVALID_PARAMETER is no answer to a valid one.
- Wine 10.0 `dlls/kernelbase/process.c` `CreateProcessInternalW` lines 531-544 (`build/external/wine-10.0`): a
  non-NULL `app_name` is used as given (an empty command line becomes `"\"%s\""` of it); only a NULL one goes through
  `get_file_name`.
- Wine 10.0 `programs/wineboot/wineboot.c` `wininit()` lines 1085-1137: the `[rename]` section is processed in order
  (`NUL` deletes, any other key `MoveFileExW(value, str, MOVEFILE_COPY_ALLOWED | MOVEFILE_REPLACE_EXISTING)`), then
  `MoveFileExW( L"wininit.ini", L"wininit.bak", MOVEFILE_REPLACE_EXISTING)`; `wmain` lines 1910-1925 run `wininit()`,
  `pendingRename()`, `RunServicesOnce`, then HKLM `RunOnce` synchronously. Windows 98 Resource Kit, Msbatch.inf sample
  (`build/rskt/wrkappd_3.htm`): Windows 98 Setup itself queues `wininit.ini,DIRNUL,,…` work for the restart.
- In-tree kernel policy: `src/kernel/fs/security_policy.c` `policy_check` refuses REMOVE and RENAME of an anchored
  object to every non-SYSTEM subject before the administrator rule (`if (l->anchor && (access&(POLICY_REMOVE|
  POLICY_RENAME))) return -EACCES;`); `policy_rule_add` anchors every node of a default rule's path, `policy_root` the
  volume root, `policy_child` gives a plain child `anchor=0`. `src/kernel/proc/posixpath.c` `remove_as_checked`
  ("REMOVE on the child (labels inherit the parent's ownership, and anchors refuse removal)") and `rename_authorize`
  (RENAME on the source, ADD on the destination's directory, REMOVE on a replaced destination): no right on the
  source's directory is part of either.

### Defect 1: lpApplicationName refused by the W32_PROCESS record validator (error 87)

Chain on the image: the desktop's `restart_launch_worker` starts `/System/Win32/runonce.exe` (pid 10 in the log) with
the handed command and `CIUKI_RUNONCE_IMAGE`; `runonce_client.c` calls `CreateProcessA(image, GetCommandLineA(), …,
"C:\\WINDOWS", …)`; kernel32 sets `handle_flags` bit 5 (`W32_SPAWN_EXPLICIT_IMAGE`) for the non-NULL application
name; the syscall entry (`syscall.c` `w32_dispatch_record`) runs `w32_record_validate`, whose
`w32_spawn_map_invalid` accepted only bits 0-1 (bits 0-1 and 4 plus the map bytes with `W32_SPAWN_STD_MAP`; mask 0xec
included bit 5) and returned -EINVAL; `k32_status(-22)` sets ERROR_INVALID_PARAMETER; runonce reports -87 and exits 1;
the desktop records `launch-failed value=87` and acknowledges the job as failed (result 2: the broker cancels it).
`w32_process_call` never ran.

Introduced by `d54b507a7` (round 5, D9), which added bit 5 to kernel32 (`sdk/win32/kernel32/process.c`) and to
`w32_process_call` but not to the validator written by fx-bc-ax8 (`6a1d6ff57`, 2026-11-11). The round 5/6 host tests
called `w32_process_call` directly, past the validator, and an fx-bc-ax8 assertion still required 0x20 to be refused.
Scope: every `CreateProcessA/W` with a non-NULL lpApplicationName on an image built from `d54b507a7` or later: both
RunOnce children of this case, `is5boot`'s engine start (`sdk/win32/is5boot/main.c:247`), TAPI assisted telephony
(`sdk/win32/tapi32/assisted.c:90`) and any application that names its image.

Fix (`src/kernel/proc/win32/records.c`): bit 5 is accepted with and without the standard descriptor map; bits 2, 3,
6 and 7 stay reserved (-EINVAL).

Test (`tests/host/win32/kernel_core_test.c`, `PASS fx-instacc round 9 RunOnce hand-off`): the record kernel32 builds
for runonce's call (the bound image as lpApplicationName, both the machine-Temp spelling and a layout-1 profile-Temp
spelling; shellaudit's RunOnce value `Cleanup` = `C:\WINDOWS\TEMP\ONCE.EXE` verbatim as the command line;
`C:\WINDOWS` as the current directory; an empty STARTUPINFO) goes through `w32_syscall`: the child starts, its
command line is the value verbatim, its image path the bound spelling. With `1f26524ed`'s `records.c` the same test
prints `status -22` and fails (kernel32: 87, the evidence). The validator matrix covers 3|bit 5 and bit 5|map
(accepted) and bits 2, 3, 6, 7 with and without the map (refused); the fx-bc-ax8 assertion now uses 0x40.

### Defect 2: WININIT.INI's retirement refused at the boot step (line 4, error -13)

`shellaudit.exe` writes three lines (`[rename]`, `NUL=…\OLD.TMP`, `…\FINAL.DAT=…\NEW.TMP`); `stage_wininit` numbers
the file's retirement (WININIT.INI -> WININIT.BAK) `number+1` = 4. The case requires that retirement (WININIT.BAK
present, WININIT.INI absent), as Windows 9x's WININIT and Wine's `wininit()` do it: line 4's EACCES is a defect, not
an expected refusal.

Cause: the boot step's re-check `rebind_file` (round 4, `30f89bb2c`) asked `check_as(source, access 0,
parent_access RW_ACCESS_REMOVE, MISSING)` for every file job: REMOVE on the source's directory. In the kernel's policy
that is the right to remove the directory itself, and `/WINDOWS` (layout 1: the `Compat/Windows` rule) is an anchor:
EACCES for every account, administrators included. Lines 2-3 (sources in the session's Temp) passed; the retirement
was cancelled at every boot. `bind_file` asked the same for a produced source (an earlier line's result), at admission
and at the boot step, so a line moving a file that an earlier line put directly in `/WINDOWS` (or at the volume root)
was refused at admission. On the image the retained WININIT.INI was then counted as an unowned input (`journal status
… inputs=1 flags=3`), with its retirement job CANCELLED, so the next restart would admit the same file again. The host
passed because the fake kernel check (`tests/host/security/restart_fixture.inc` `decide`) had no anchor rule.

Fix (`apps/registry/restart_work.c`): `rebind_file` checks the source's own right (REMOVE for DELETE/RMDIR, RENAME
for RENAME/RETIRE) with MISSING (the kernel applies it when the source exists, as unlink and rename do), nothing on its
directory; `bind_file` checks a produced source with the job's right on the object (it exists at the boot step) and
ADD on its directory (the right that creates it there; a new child's label is its directory's, `policy_child`).
Nothing is widened: the checks of an existing source at admission (object RENAME/REMOVE, pinned) and of the target
(REMOVE on a replaced target, ADD on its directory) are unchanged and equal the kernel's own. The fake gains
`anchored()` (policy_check's rule: root, every default rule path and its ancestors, profile roots).

Tests (`tests/host/security/restart_work_test.c`): the session replica of acc-installer-restart now asserts the
evidence sequence (line 2 delete, line 3 rename, line 4 retire, `applied=3 held=0 cancelled=0 failed=0 deferred=0
programs=3`) and the bound images the desktop hands to runonce (`C:\WINDOWS\TEMP\ONCE.EXE`, `C:\WINDOWS\TEMP\EX.EXE`,
the strings the kernel test drives through the syscall); with `1f26524ed`'s `restart_work.c` it prints the image's
`restart wininit line=4 result=refused error=-13` and `restart boot jobs=6 applied=2 held=0 cancelled=1 failed=0
deferred=0 programs=3 uncertain=0 waiting=0 kept=4` and fails. New engine case `anchor_cases` (`PASS anchored
directory`): `NUL=C:\WINDOWS\OLD.DLL`, `C:\WINDOWS\A.TMP=C:\WINDOWS\TEMP\X.TMP`, `C:\WINDOWS\B.DAT=C:\WINDOWS\A.TMP`
(a produced source in the anchor) and the retirement: admitted with nothing refused, all applied at the next boot;
`/WINDOWS` itself still refused (REMOVE) to an administrator.

### Records the rerun must show (acc-installer-restart)

Second boot, in order: `[user N] [registry] restart wininit line=2 op=delete`, `… line=3 op=rename`,
`… line=4 op=retire`, `[user N] [registry] restart boot jobs=6 applied=3 held=0 cancelled=0 failed=0 deferred=0
programs=3 uncertain=0 waiting=0 kept=3 boot=2 error=0`; at logon `[console] [win32] restart journal status programs=3
personal=0 held=0 uncertain=0 inputs=0 …`; `[user N] [win32] restart begin flags=2`; `restart hand uid=1000 job=4
queue=1 handed=1`, runonce.exe started, `[win32] start pid=… exe=…ONCE.EXE ` (its spelling is the bound physical
path), `restart done uid=1000 job=4 … result=finished launch-error=0 error=0`; the same for `EX.EXE` (job 5), job 6
`consumed=1`; `[user N] [win32] restart complete handed=3` and `[console] [win32] restart complete value=0`. Absent:
`restart runonce launch-failed value=`, `restart wininit line=4 result=`. Disk: FINAL.DAT, WININIT.BAK, child.done;
no WININIT.INI, OLD.TMP, NEW.TMP.

### Numbers

No new syscall, operation, message, record or public header; `handle_flags` bit 5 was already declared in
`src/kernel/include/ciuki/w32_core.h` (round 5). No kernel32 change: the Wine upper manifest is unaffected.
