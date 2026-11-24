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
