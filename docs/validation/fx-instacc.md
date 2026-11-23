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
