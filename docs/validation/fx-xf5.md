# fx-xf5: Win32 RegLoadKey / RegUnLoadKey / RegSaveKey / RegReplaceKey over the registry service

- **Directive:** `docs/directives/fx-xf5.md` (beta row XF-5 of `docs/design/os-feature-inventory.md`).
- **Date:** 2026-11-23 (clock read before writing), worktree `wt/xf5`, base `b05995425`.
- **Earlier evidence:** [fx-gap61-formats](fx-gap61-formats.md) (REGEDIT4/5.00 and CREG in libreg and
  regedit, the libyal-based parser/emitter `sdk/libreg/winreg.inc`), [fx-bc-ax8](fx-bc-ax8.md) (the row's
  origin).
- Host evidence only: no QEMU, no image build, no Windows 98 run. The guest check is the lead's (section 7).

## 1. Sources and what they settle

| Source | Taken from it |
| --- | --- |
| Microsoft Learn [RegLoadKeyA](https://learn.microsoft.com/en-us/windows/win32/api/winreg/nf-winreg-regloadkeya) | "Creates a subkey under HKEY_USERS or HKEY_LOCAL_MACHINE"; "always loads information at the top of the registry hierarchy. The HKEY_CLASSES_ROOT and HKEY_CURRENT_USER handle values cannot be specified"; the file "must be a local file that was created with the RegSaveKey function". |
| Microsoft Learn [RegUnLoadKeyA](https://learn.microsoft.com/en-us/windows/win32/api/winreg/nf-winreg-regunloadkeya) | the key "must have been created by using the RegLoadKey function"; HKLM/HKU only. |
| Microsoft Learn [RegSaveKeyA](https://learn.microsoft.com/en-us/windows/win32/api/winreg/nf-winreg-regsavekeya) | saves "the specified key and all of its subkeys and values to a new file"; "If the file already exists, the function fails"; a partial failure leaves a corrupt file (hence the temporary + rename here). |
| Microsoft Learn [RegReplaceKeyA](https://learn.microsoft.com/en-us/windows/win32/api/winreg/nf-winreg-regreplacekeya) | "so that when the system is next started, the key and subkeys will have the values stored in the new file"; a key that is not a hive root is walked up to its hive root; "If the subkey does not exist, it is created"; lpOldFile "receives a backup copy". |
| Microsoft Learn [RegRestoreKeyA](https://learn.microsoft.com/en-us/windows/win32/api/winreg/nf-winreg-regrestorekeya) | NT semantics only (open-handle refusal, REG_FORCE_RESTORE). |
| Win32 SDK of the Windows 95/98 era, archived MSDN: [RegLoadKey](https://techshelps.github.io/MSDN/WINBASE/devdoc/live/pdwbase/regapi_19h5.htm), [RegSaveKey](https://techshelps.github.io/MSDN/WINBASE/devdoc/live/pdwbase/regapi_0b3t.htm), [RegUnLoadKey](https://techshelps.github.io/MSDN/WINBASE/devdoc/live/pdwbase/regapi_8lkp.htm), [RegReplaceKey](https://techshelps.github.io/MSDN/WINBASE/devdoc/live/pdwbase/regapi_7smx.htm), [RegRestoreKey](https://techshelps.github.io/MSDN/WINBASE/devdoc/live/pdwbase/regapi_3ha1.htm); older Win32 reference [RegLoadKey](https://pic.hallikainen.org/techref/os/win/api/win32/func/src/f73_1.htm), [RegReplaceKey](https://pic.hallikainen.org/techref/os/win/api/win32/func/src/f73_9.htm) | Windows 95 notes: "Security privileges are not supported or required" (the SE_BACKUP/SE_RESTORE checks are NT only); RegSaveKey: "If the file already exists, the function fails with the ERROR_REGISTRY_IO_FAILED error" (NT: ERROR_ALREADY_EXISTS) and the new file gets the archive, hidden, read-only and system attributes; RegLoadKey/RegSaveKey "do not support long file names"; RegRestoreKey: "Windows: Unsupported". |
| Microsoft KB 214775, [PRB: RegReplaceKey Fails If User Profiles Are Enabled](https://ftp.zx.net.nz/pub/archive/ftp.microsoft.com/MISC/KB/en-us/214/775.HTM) | On Windows 95/98/Me, RegReplaceKey on the logged-on user's key with user profiles enabled returns 0x57 (ERROR_INVALID_PARAMETER); Microsoft recommends replacing System.dat/User.dat in real mode instead. |
| Windows 98 Resource Kit ch. 31 (`build/rskt/wrkc31_1.htm`) | "Hardware or computer-specific settings (the hardware profile) are contained in the System.dat file"; "User-specific information, in the form of user profiles, is contained in the User.dat file" (`Windows\Profiles\User_Name\User.dat`). |
| Wine 10.0 `dlls/kernelbase/registry.c` RegLoadKeyW/RegUnLoadKeyW/RegSaveKeyExW/RegRestoreKeyW, `dlls/advapi32/registry.c` RegSaveKeyW/RegReplaceKeyW, `server/registry.c` load_registry/unload_registry/save_registry (`build/external/wine-10.0`) | unload with an open handle: STATUS_CANNOT_DELETE (ERROR_ACCESS_DENIED); a permanent hive (HKU\.Default): ERROR_ACCESS_DENIED; saving works from the key's own hive; RegReplaceKey and RegRestoreKey are stubs in Wine. |
| Wine 10.0 `dlls/advapi32/tests/registry.c` `test_reg_load_key` | the conformance sequence adapted in section 5 (`wine` case). |
| libyal libcreg, [Windows 9x Registry File (CREG) format](https://github.com/libyal/libcreg/blob/main/documentation/Windows%209x%20Registry%20File%20(CREG)%20format.asciidoc) | the file format; implemented and cross-checked in fx-gap61 (`sdk/libreg/winreg.inc`, `tests/host/win32/formats/regfixtures.py`). |

The four calls are Windows 98 SE ADVAPI32 exports (`config/win98-exports.json`); before this change they were
the W21 ERROR_CALL_NOT_IMPLEMENTED stubs. RegRestoreKeyA/W stay that stub: the Windows 95/98 SDK lists the
function as unsupported, which is what a 9x program expects.

## 2. Design

**Who touches the files.** The registry is served by the SYSTEM registry broker (`apps/registry`), and
`docs/design/user-security-contract.md` keeps authoritative hive files service-only. A RegLoadKey path names a
user's file, so the broker must not open it (a confused deputy). The calling process does all file I/O with
its own rights, in ADVAPI32 (`sdk/win32/advapi32/registry_hive.c`, KERNEL32 `CreateFileW`, `ReadFile`,
`WriteFile`, `FlushFileBuffers`, `MoveFileW`, `DeleteFileW`, `GetFullPathNameW`). The service only parses and
serialises CREG images through a per-client stage, and records the loaded file's full path as an opaque string.

**Protocol.** There is one new request, `W32R_HIVE = 28`, the next free number after `W32R_PRINT_NOTIFY = 27`
(numbers 1-27, 0x100-0x10c, 0x140-0x145, 0x180-0x182, 0x1c0 and 0x1d0 are taken). The action is in `index`:
STAGE 1, LOAD 2, UNLOAD 3, SAVE 4, READ 5, REPLACE 6. The request is documented in `sdk/win32/include/w32/server.h`
and pinned in `tests/host/abi_layout_test.c`. A stage holds at most `W32R_HIVE_MAX` = 4 MiB (the CREG file
limit, `WINREG_FILE_MAX`). One stage is kept per client, at most `W32R_HIVE_STAGES` = 4 at once, and a client's
exit releases it. There are no new structures. `ntdll` routes the request to the broker like the key calls
(`sdk/win32/ntdll/server.c`) and translates handle aliases (`registry_handles.h`). The broker admits it and
treats LOAD, UNLOAD and REPLACE as mutations for the read-cache barrier (`apps/registry/broker.c`). A
user-session w32srv refuses it with 5, as it refuses the key calls.

**Loaded hives.** A loaded hive is hive `WR_HIVE_FILE + f` (0x40000000+), with its own record
(`struct wr_file_hive` in `apps/w32srv/registry.h`). It hangs under HKLM or HKU like any key, so every registry
call and Registry Editor (which goes through the same service) see it while it is loaded. `wr_hive_end`
excludes these hives from the CRG slot commits; since round 2 their changes go to the service's own
`LOADED.CRG` record (section 8.3). A change marks the hive unsaved and increments its generation.
RegUnLoadKey runs as follows:

1. UNLOAD flags 0. Open handles into the hive give 5. An unchanged hive is unloaded.
2. A changed hive returns disposition 1 with the staged image, its generation and the recorded path.
3. The client writes the file back with its own rights and sends UNLOAD flags 1 with that generation.
4. The service unloads only if nothing changed in between. Otherwise the client writes again (at most 8 times).

**Retained handles.** ntdll keeps idle broker handles for read-only opens (`registry_handles.h`). Such a
handle would keep a loaded hive busy forever. OPEN/CREATE replies for keys of a loaded hive therefore carry
`type = W32R_KEY_LOADED`, and ntdll does not retain them.

**Atomic files.** Every image is written to a temporary `~RG<hex>.TMP` in the target folder, flushed, then
renamed. Windows 9x `MoveFileEx` has no MOVEFILE_REPLACE_EXISTING (the CiukiOS KERNEL32 returns 120, as Windows
9x does), so a write-back over an existing file first renames the old file to `~RG<hex>.BAK`, then renames the
temporary into place, then deletes the backup. A complete hive is always under one of the two names, and a
failed rename restores the old file. RegSaveKey never replaces a file.

**RegReplaceKey.**
- *Machine hive.* The key (HKLM, HKCR or any key of hive 0) walks up to SYSTEM.DAT's equivalent, the
  machine hive. The client writes the backup (lpOldFile, a new file) from the service's memory and stages
  lpNewFile. The service validates it and keeps it as a CRC-checked record `SYSTEM.NEW` beside the SYSTEM.CRG
  slots. At the service's next start (`wr_load` then `wr_hive_pending`), a valid record replaces HKEY_LOCAL_MACHINE.
  The replacement is committed to the slots before the record is cleared. A torn or invalid record is logged,
  cleared and ignored.
- *Loaded hive (Windows NT model).* The hive file becomes lpOldFile and lpNewFile takes its name. The loaded
  keys keep writing back to the backup until they are unloaded, and the next RegLoadKey of the file reads the
  new hive.
- *Refusals.* A user profile hive (HKU\.DEFAULT, HKU\<SID>, USER.DAT's equivalent) and the volatile
  HKCC/HKDD return 87. CiukiOS always runs with profiles; see KB 214775.

**Security (CiukiOS role model).**
- Only an administrator (uid 0 or group 544, the broker's `wr_administrator`) may load under, replace or
  unload HKLM hives. Other callers get ERROR_ACCESS_DENIED (5), the refusal code CiukiOS already uses for
  registry policy. Windows 9x never returned NT's ERROR_PRIVILEGE_NOT_HELD.
- An HKLM hive follows HKLM's rule: everyone reads it, administrators write it.
- An HKU hive belongs to its loader and to the administrators (another user's hive rule, `wr_key_policy`).
  Only the loading account may unload or replace it. That account recorded the path, so no other account's
  process writes to a path it did not name.
- HKU names `S-1-*` and `.DEFAULT` are refused (5). They are the profile hives the broker mounts per account.
- RegSaveKey needs no privilege, as on 9x. It saves the keys of the key's own hive that the caller may read,
  as Windows saves one hive's cells.

**Format.** The CREG writer and parser are winreg.inc's, included by the service (`apps/w32srv/hive.inc`).
- winreg.h gains `WINREG_VALUE_RAW`, a writer-only event that stores bytes of any type as given. libreg
  never emits it, and its import sink refuses it.
- The service keeps REG_SZ, REG_EXPAND_SZ and REG_MULTI_SZ as UTF-16LE. A Windows 9x hive stores them as
  ANSI, mapped one code unit to one Windows-1252 byte: NULs and REG_MULTI_SZ lists survive, a character
  Windows-1252 lacks is `?`, and a surrogate pair is one `?`.
- Value types 0, 1, 2, 3, 4 and 7 round-trip. Another type read from a file is kept as REG_BINARY, because
  the service has no other type.

## 3. Behaviour against Windows 98

| Call | Windows 98 | CiukiOS (this change) |
| --- | --- | --- |
| RegLoadKey HKLM/HKU, new name | loads the hive | same; HKLM for administrators only (5 otherwise) |
| RegLoadKey HKCR/HKCU/another handle | refused | 87 |
| RegLoadKey name with `\`, empty, NULL; empty file | refused | 87 (Wine test: "" file is ERROR_INVALID_PARAMETER) |
| RegLoadKey missing file | file must exist (9x SDK) | 2, from the caller's own CreateFile |
| RegLoadKey not a CREG file (NT regf, garbage, < 32 bytes) | refused | 1009 ERROR_BADDB |
| RegLoadKey existing subkey name | refused | 183 ERROR_ALREADY_EXISTS |
| RegLoadKey of a file already loaded | file in use | 32 ERROR_SHARING_VIOLATION |
| RegUnLoadKey with an open handle | refused | 5 (NT STATUS_CANNOT_DELETE) |
| RegUnLoadKey HKU\.Default | refused | 5 (Wine test) |
| RegUnLoadKey of a key that was not loaded / missing | refused | 87 / 2 |
| RegUnLoadKey after changes | changes are in the file | written back by the unloading process, atomically |
| RegSaveKey to an existing file | ERROR_REGISTRY_IO_FAILED (Windows 95 note) | 1016, file untouched |
| RegSaveKey file attributes | archive, hidden, read-only, system (Windows 95 note) | the same (round 2); a write-back keeps the file's attributes |
| RegSaveKey security attributes | not supported on 9x | ignored |
| RegReplaceKey machine hive | applied at the next start | applied at the registry service's next start |
| RegReplaceKey user hive with profiles | ERROR_INVALID_PARAMETER (KB 214775) | 87 |
| RegRestoreKey | unsupported | 120 ERROR_CALL_NOT_IMPLEMENTED (unchanged W21 stub) |

## 4. Files

- Service: `apps/w32srv/hive.inc` (new, included by `registry.c`); `registry.c` (loaded-hive lookup,
  accounting, policy, `walk` checks a loaded hive root by its own rule, hive roots are not deletable as keys,
  exit/destroy release); `registry.h`; `storage.c` (`wr_load` applies `SYSTEM.NEW`, mount numbers stay below
  `WR_HIVE_FILE`); `main.c` (RPC name).
- Broker: `apps/registry/broker.c`. ntdll: `server.c`, `registry_handles.h`.
- ADVAPI32: `sdk/win32/advapi32/registry_hive.c` (new). Facade build: `scripts/win32/facades.py` (source and
  five KERNEL32 imports). Export table: `scripts/win32/win98_exports.py` (eight names move to implemented).
- Protocol: `sdk/win32/include/w32/server.h`. libreg: `winreg.h`, `winreg.inc`, `registry.c` (`WINREG_VALUE_RAW`).
- Tests: `tests/host/win32/registry_hive_test.c`, `tests/host/win32/test_registry_hive.py`,
  `tests/win32/fixtures/xf5hive/xf5hive.c`, `tests/host/win32/installers/test_xf5hive.py`,
  `tests/host/abi_layout_test.c`. Classification: `config/native-layout-classes.json` (four new hits).

## 5. Host tests

The production ADVAPI32 client and w32srv service, with KERNEL32's file calls modelled on POSIX files with
fault injection, run under ASan/UBSan with LeakSanitizer on (`test_registry_hive.py`):

| Case | What it proves |
| --- | --- |
| `wine` | Wine's `test_reg_load_key`. It saves a branch, loads it as HKLM\Test, sets a value, gets 5 while the handle is open, unloads, gets 87 for an empty file name, reloads and finds the value (Wine has this check as `todo_wine`; it passes here), and gets 5 for HKU\.Default. Keys of a loaded hive are marked `W32R_KEY_LOADED`; others are not. |
| `errors` | Every refusal of section 3, the HKU profile names, hive-root deletion, protocol misuse, and the stage bound (a fifth client gets 8 until the others exit). |
| `roundtrip` | A 1500-key branch with every type, Windows-1252 letters, a character outside Windows-1252 and a surrogate pair, saved through several 64 KiB READ parts into several RGDB blocks. The independent reader (`regfixtures.creg_read`) finds exactly the expected ANSI file. Loading it gives the expected tree, and saving it again gives the same bytes. |
| `import` | Files written by the independent fixture writer (`regfixtures.creg_build`: one block and two blocks, types 0/1/2/3/4/5/7, Windows-1252 names) load under HKU as expected, with type 5 kept as REG_BINARY. |
| `concurrent` | Another process sees and changes the loaded hive, and its open handle blocks the unload. During the first write-back the hive changes again: the commit is refused, the client writes again, and the file holds both changes. An exiting client releases its stage. |
| `atomic` | A disk-full write on save leaves no file and no temporary. A failed write-back leaves the hive loaded and the file unchanged. A failed rename restores the old file from its backup name. |
| `secure` | On the secured (broker) service: Standard users read HKLM and save it but cannot load under HKLM. Their own HKU hive is theirs: another Standard user neither reads, unloads nor replaces it, and an administrator reads it but cannot unload it. An HKLM hive is read-only to Standard users, and their change to their own hive reaches their file. |
| `replace` | A bad new file is refused and leaves no backup. The machine hive is replaced only at the next start, and a later start keeps it; the backup holds the previous hive. A torn record is ignored and cleared. A loaded hive's file becomes the backup and the new file takes its name; later changes go to the backup. |

Mutation checks: removing the generation check in UNLOAD fails `concurrent` (`registry_hive_test.c:437`), and
restoring the parent-hive policy check in `walk` fails `secure` (`registry_hive_test.c:509`).

## 6. Results

See `build/codex/xf5-report.md` (exact commands and exit codes). All of the following pass:
- the new suites;
- `tests.host.win32.formats.test_xf5_registry`, `tests.host.test_registry`, `test_registry_rollback` and
  `tests.host.desktop.test_regedit` (libreg);
- `tests.host.win32.test_registry` (26 tests, including the ntdll/broker transport and the torn-write sweep);
- `tests.host.win32.test_w32exports`;
- `tests.host.security.test_win32_broker`, `test_runtime_protocol` and `test_registry_checker`;
- the ABI section (4877 checks) and the native-layout inventory/contract.

## 7. Open

- **Windows 98 acceptance.** No Windows 98 system was run and no real SYSTEM.DAT/USER.DAT was available. The
  files follow the libyal specification and are read back by an independent reader, but Windows 98 loading a
  file written here is unverified. The header fields the specification marks unknown are written as zero.
- **Guest and H1 check (lead).** `tests/win32/fixtures/xf5hive/xf5hive.c` builds `XF5HIVE.EXE` (import check:
  `tests.host.win32.installers.test_xf5hive`). It saves HKCU\Software\CiukiOS\XF5Hive to
  `C:\WINDOWS\TEMP\XF5HIVE.DAT` (attributes 0x27 since round 2), gets 1016 on a second save, loads the file as
  HKU\XF5Hive, gets 5 on unload while a handle is open, unloads (written back), reloads and finds the change,
  gets 120 from RegRestoreKeyA, checks that the read-only file refuses DeleteFileA (5), and cleans up. It
  writes `C:\WINDOWS\TEMP\XF5HIVE.TXT` "PASS xf5hive 33 checks" and exits 0. The H1-adapter run of the same
  program (`test_hive_calls_from_a_program`) passes since round 2 with the integration worktree's upper PEs
  ("PASS xf5hive 29 checks" with `/H1`, section 8.4).
- **Restart path.** The next-start replacement runs in `wr_load` of every service start. A QEMU check is
  RegReplaceKey(HKLM) as an administrator followed by a restart.
- **Windows 95 details not reproduced.** The Windows root as the default folder of a bare file name (the
  current folder is used, as on NT); 8.3-only file names. (The RegSaveKey attributes are reproduced since
  round 2, section 8.2.)

## 8. Round 2 (lead decisions of 2026-11-23 09:08)

Recorded 2026-11-23 (clock read before writing). Host evidence only; no QEMU, no image build.

### 8.1 Error codes against Wine's Windows 9x records (decision 1)

Wine's `dlls/advapi32/tests/registry.c` was read in the releases that still ran on Windows 9x test machines
and in the current one: [wine-1.0](https://github.com/wine-mirror/wine/blob/wine-1.0/dlls/advapi32/tests/registry.c),
[wine-1.2](https://github.com/wine-mirror/wine/blob/wine-1.2/dlls/advapi32/tests/registry.c),
[wine-1.4](https://github.com/wine-mirror/wine/blob/wine-1.4/dlls/advapi32/tests/registry.c),
[wine-1.6](https://github.com/wine-mirror/wine/blob/wine-1.6/dlls/advapi32/tests/registry.c),
[wine-1.8](https://github.com/wine-mirror/wine/blob/wine-1.8/dlls/advapi32/tests/registry.c),
[wine-2.0](https://github.com/wine-mirror/wine/blob/wine-2.0/dlls/advapi32/tests/registry.c) and
Wine 10.0 (`build/external/wine-10.0`).

- These files hold Windows 9x results for other calls (for example "ERROR_FILE_NOT_FOUND /* Win9x,ME */" for
  RegOpenKey, `broken(!ret) /* win9x */` for volatile children in wine-1.2).
- They hold **no Windows 9x value** for RegLoadKey, RegUnLoadKey or RegSaveKey. In wine-1.0 to 1.6,
  `START_TEST` runs `test_reg_save_key`, `test_reg_load_key` and `test_reg_unload_key` only
  `if (set_privileges(SE_BACKUP_NAME, TRUE) && set_privileges(SE_RESTORE_NAME, TRUE))` (wine-1.2 lines
  2008-2017). From wine-1.8 each test calls `win_skip` when `set_privileges` fails (wine-1.8 lines 1550-1606).
- `set_privileges` begins with `OpenProcessToken`, which Windows 9x does not implement. Wine records this in
  [wine-1.2 dlls/advapi32/tests/security.c](https://github.com/wine-mirror/wine/blob/wine-1.2/dlls/advapi32/tests/security.c)
  lines 1201-1204: `if(!ret && (GetLastError() == ERROR_CALL_NOT_IMPLEMENTED)) win_skip("OpenProcessToken is not
  implemented")`. On Windows 9x the hive tests were therefore always skipped.
- RegReplaceKey and RegRestoreKey are not tested in any of these versions.

**Result.** No error code of section 3 is contradicted or settled by a Wine Windows 9x record. The choices stay:
- RegSaveKey on an existing file: 1016. This is the only one with a Windows 9x source, the Win32 SDK's
  Windows 95 note (section 1).
- RegReplaceKey on a profile hive: 87 (KB 214775).
- The Wine NT results used as reference: unload with an open handle 5; HKU\.Default 5; empty file name 87.
- CiukiOS's own choices, with no Windows 9x record: existing name 183; file in use 32; non-CREG file 1009;
  not a loaded hive 87; HKU `S-1-*`/`.DEFAULT` 5; refusal for non-administrators 5.

### 8.2 RegSaveKey attributes (decision 2)

The Win32 SDK of the Windows 95/98 era
([RegSaveKey](https://techshelps.github.io/MSDN/WINBASE/devdoc/live/pdwbase/regapi_0b3t.htm), read again
for this round) says:
- "Windows NT: The new file has the archive attribute."
- "Windows 95: The new file has the archive, hidden, read-only, and system attributes."

The same page keeps "Windows 95: If the file already exists, the function fails with the
ERROR_REGISTRY_IO_FAILED error", so the 1016 code stays.

`sdk/win32/advapi32/registry_hive.c` now does the following:
- *RegSaveKey.* The new file gets `FILE_ATTRIBUTE_ARCHIVE | HIDDEN | READONLY | SYSTEM` (0x27). The
  attributes are set with `SetFileAttributesW` once the final name holds the complete image. A failure there
  leaves a complete hive and is not the call's failure.
- *Write-back (RegUnLoadKey).* The file keeps the attributes it had, as Windows 9x rewrites a hive file in
  place. The old file's backup name is made writable (FILE_ATTRIBUTE_NORMAL) before it is deleted, because
  DeleteFile refuses a read-only file.
- *RegReplaceKey's backup file.* It is not a RegSaveKey file; its attributes are not documented and stay as
  created (archive).
- *Facade imports.* `scripts/win32/facades.py` adds the `SetFileAttributesW` KERNEL32 import.

CiukiOS's kernel already has the FAT semantics this needs (`src/kernel/proc/win32/files.c`): `W32_F_ATTR`
stores `flags & 0x27`, `W32_F_DELETE` refuses a read-only file with 5, and `W32_F_MOVE` renames it.

The `XF5HIVE.EXE` fixture now checks 0x27 after RegSaveKey and after the write-backs. It also checks that
DeleteFileA of the read-only file fails with 5, then clears the attributes and deletes the file (33 checks).

### 8.3 Changed loaded hives survive a broker restart (decision 4)

**Constraint.** The registry service is the SYSTEM broker, and a RegLoadKey file is a path a program named.
- The kernel resolves a path in the caller's session/user view (`vfs.c` `normalize` -> `layout_view`,
  per-subject views, `docs/design/native-layout-contract.md`) and checks it against the caller's rights
  (`table_authorize`).
- The service cannot open a file as another account (no impersonation call in `ciuki/security.h`, no
  descriptor passing over channels).
- If the service wrote the client's path with its own SYSTEM rights, it could reach a different file, or one
  the loader may not write: a confused deputy (`docs/design/user-security-contract.md`).

So the file itself is still written only by the loading account's process.

**What the service now commits.** The changed loaded hives go to the service's own record, `LOADED.CRG.0/.1`.
- *Location.* Beside SYSTEM.CRG in `/System/Security/Registry/Machine`, which is service-only.
- *Format.* A CRC-checked header and body: the hive's root, loader uid, recorded path and name, then every
  key and value lossless, as the service holds them. It is not converted to CREG.
- *When.* By the same rule as the other hives: `wr_lazy_due` from `wr_tick`, `wr_hive_deadline` and
  `wr_hive_retry` (2000 ms after the first change, later while requests flow, at most 10 s). Also by
  `wr_flush`, which covers RegFlushKey, the broker's orderly stop and shutdown.
- *Writing.* Two slots, written alternately. An existing slot is overwritten in place, then fsynced once (the
  fx-w32fix round 2 rule). The newer valid slot wins, and a torn slot falls back to the older one.
- *Restart.* `wr_load` mounts the recorded hives again (`wr_loaded_restore`), still unsaved and owned by their
  loader.
- *Adoption.* The owner's RegLoadKey of the same file under the same name adopts the restored hive, so the
  program that loaded it before the restart goes on. Another account gets 183, as before.
- *Unload.* The owner's unload writes the hive to the file as before, and the record drops it at once.

The record is never part of a Registry Checker backup (`apps/sysrecovery/regcheck.c` takes only the SYSTEM.CRG
slots and the `.reg` roots).

**Host test** (`registry_hive_test.c` `persist`, run by `test_loaded_hive_survives_a_killed_broker`):
1. The secured service (the broker's registry service) runs in a child process. An administrator loads an
   HKLM hive and a Standard user an HKU hive, and both change them.
2. The lazy rule is checked: nothing is written before 2000 ms, and the commit is postponed to 4500 ms by a
   request at 2500 ms. After a later change that is never committed, the child is killed with SIGKILL.
3. The parent checks the record with an independent Python parser (both CRC-32s, the committed values, no
   uncommitted key). The hive file is unchanged at that point (independent CREG reader).
4. The next start mounts both hives with the committed change only. Another Standard user can neither read nor
   unload or adopt the hive. The owner adopts it (a second load gets 183) and unloads it. The hive file then
   holds the change (independent CREG reader). The administrator unloads the restored HKLM hive directly.
5. After the unloads, a restart mounts nothing, also when the service is killed right after an unload.
6. An orderly stop and RegFlushKey commit at once.
7. A torn newer slot falls back to the older record.

Mutation checks, each restored afterwards:

| Change | Result |
| --- | --- |
| no lazy commit in `wr_tick` | `persist` fails (record missing) |
| no `wr_loaded_restore` | `persist` fails |
| no immediate record commit at unload | `persist` fails (hive mounted again after the kill) |
| no adoption | `persist` fails |
| no RegSaveKey attributes | `attributes` fails |
| read-only backup not made deletable | `attributes` fails (leftover backup) |

**Still the file's limit.** A change reaches the hive *file* only when the owner unloads the hive (or an owner's
program adopts and unloads it). If the loading program never unloads it, the changes stay in the record and
in the loaded hive. Writing the file without the owner needs a kernel facility to act with the loader's
credential and view (lead/owner decision, report).

### 8.4 Integration SDK, recovery set and the H1 run (decision 5)

- `build/tools/ciuki-sdk` is a symbolic link to the integration SDK
  (`/home/peronslayer/Desktop/CiukiOS-wt-beta-img53L/build/tools/ciuki-sdk`). `tests.host.test_recovery_set`
  passes with it (3 tests).
- `XF5HIVE.EXE` runs on the H1 adapter (`tests.host.win32.installers.test_xf5hive`). It uses this worktree's
  core DLL store (`scripts/win32/builtins.py`) and the integration worktree's Wine upper PEs through
  `CIUKI_IS5_UPPER`; their 32 hashes match `config/wine-upper.json`. Result: `PASS xf5hive 29 checks`, exit 0.
- Two adapter limits apply to this run:
  - At this branch's base the adapter's `tests/host/win32/installers/service_bridge.c:212` does not compile.
    The integration head fixes it, and that file was used for the run and restored afterwards (not part of
    this change).
  - The adapter's file service (`host_services.py` action 8 and `info`) keeps only the read-only bit as a
    POSIX mode and lets a read-only file be deleted. The test therefore passes `/H1`, which skips the four
    attribute checks (7, 29-31). The guest run takes no switch.

### 8.5 Results

See `build/codex/xf5-report.md`.

## 9. Round 3 (lead decisions of 2026-11-23 09:42)

Recorded 2026-11-23 (clock read before writing, 09:56 CET). Host evidence only; no QEMU, no image build.

### 9.1 Sources

| Source | Taken from it |
| --- | --- |
| ReactOS `ntoskrnl/config/cmapi.c` CmLoadKey, [raw](https://raw.githubusercontent.com/reactos/reactos/master/ntoskrnl/config/cmapi.c) | the caller's security context is captured (`SeCreateClientSecurity(PsGetCurrentThread(), ...)`) and handed to the hive open; a new hive is synced (`HvSyncHive`) at load; CmUnloadKey flushes (`CmFlushKey(Kcb, TRUE)`, status ignored) and then closes the files (`CmpCloseHiveFiles`). |
| ReactOS `ntoskrnl/config/cmlazy.c` CmpCmdHiveOpen, CmpLazyFlush, [raw](https://raw.githubusercontent.com/reactos/reactos/master/ntoskrnl/config/cmlazy.c) | "Open the file in the current security context" (impersonation only as a retry after an access error); the lazy flusher syncs dirty hives every `CmpLazyFlushIntervalInSeconds = 5`. |
| ReactOS `ntoskrnl/config/cmsysini.c` CmpInitHiveFromFile, CmShutdownSystem, [raw](https://raw.githubusercontent.com/reactos/reactos/master/ntoskrnl/config/cmsysini.c) | the hive opens with its log, `CmpOpenHiveFiles(HiveName, L".LOG", ...)`; shutdown flushes every hive (`CmpDoFlushAll(TRUE)`) and closes its files. |
| ReactOS `ntoskrnl/config/cminit.c` CmpOpenHiveFiles, CmpInitializeHive, [raw](https://raw.githubusercontent.com/reactos/reactos/master/ntoskrnl/config/cminit.c) | primary and log handles are kept in the hive (`FileHandles[HFILE_TYPE_PRIMARY]`, `[HFILE_TYPE_LOG]`); the log is created when missing (`FILE_OPEN_IF`) and a log that cannot be opened is tolerated (`*Log = NULL`). |
| ReactOS `sdk/lib/cmlib/hivewrt.c` HvSyncHive, HvpWriteLog, HvpWriteHive, [raw](https://raw.githubusercontent.com/reactos/reactos/master/sdk/lib/cmlib/hivewrt.c) | before Vista the log is written and flushed first, then the primary, with the base block's Sequence1/Sequence2 bracketing each write. |
| CiukiOS `src/kernel/proc/channel.c`, `security.c`, `fdtable.c`, `win32/objects.c` | no existing way to pass an open file to a SYSTEM service: service channels refuse attachments (`channel_send`: `c->service && w->fd_count` is EPERM), attachments carry surfaces only (`surface_attachment`), `channel_endpoint_handoff` is the spawn-time endpoint handoff, and `DuplicateHandle` needs the same credential (`objects.c duplicate`: `security_same`). A description keeps its opener's subject and the rights granted at open (sec-k03, `file_description_authorize_locked`). |
| CiukiOS `apps/systools/sched.c` `st_boot_identity` (fx-schtasks round 2) | the boot identity: `ciuki_recovery_status().boots`, the kernel's persistent per-start counter. |

### 9.2 Design (decision 1: the hive file handle, NT model)

**Kernel facility (the smallest one).** Call 101 gains one operation, `CIUKI_SECURITY_SERVICE_FILE = 22`
(the next free number after `CIUKI_SECURITY_REMOTE_SESSION_QUERY = 21`), with one 32-byte record,
`struct ciuki_security_file` (`abi.h`), passed in at `spawn_address` and returned at `output_address`.
- *GIVE* (action 1): the client end of a service link (`endpoint_fd`, side 0, its bound subject) puts
  an open file in one of the link's `CIUKI_SECURITY_FILE_SLOTS = 2` slots. `file` is the caller's
  descriptor, or with `CIUKI_SECURITY_FILE_WIN32` its Win32 file handle; `CIUKI_SECURITY_FILE_NONE`
  empties the slot. Only a local regular file is accepted (a FAT file node; not a directory, device,
  network or read-only-provider file). The description is retained by the link; a slot's previous
  file is released.
- *TAKE* (action 2): the server end of the link (side 1, its bound subject, accepted) moves the slot's
  file into its own descriptor table (close-on-exec, lowest free descriptor); `file` returns the
  descriptor and `access` the description's `O_ACCMODE`. An empty slot is ENOENT.
- A link's pending files are released when either end of the link is closed.
- No authority is added. The service receives the *same* open description: its access mode and the
  rights granted at open stay those of the client (sec-k03: every later operation is checked against
  them), and the file is the object the client resolved in its own view, not a path.

**Who opens.** ADVAPI32 opens the hive file read/write in the calling process, in its own session view
and with its own rights (`CreateFileW`, `FILE_SHARE_READ | FILE_SHARE_DELETE`: other processes may read
it and RegReplaceKey may rename it, nobody else may write it, as NT keeps a loaded hive locked), and its
log `<file>.LOG` (created when missing, hidden; a log that cannot be opened is tolerated as in NT).
A Windows 9x hive is read-only (RegSaveKey's 0x27): the read-only attribute is cleared for the open and
restored at once, as the Windows 9x registry writes its own read-only SYSTEM.DAT/USER.DAT; the open
description keeps write access (the kernel checks the FAT read-only bit at open, not per write).
ntdll hands both files to the broker over the process's REGISTRY link (GIVE, slots 0 and 1) and sends the
W32R_HIVE request on the same link under the same transport lock (`w32_registry_hive_exchange`), so no
other request of the process comes between. The broker TAKEs them while it serves that request.

**Who writes.** The service keeps both descriptors with the loaded hive and never names the file by
path again. It reads the hive through the descriptor at load and writes it through the descriptor:
1. the log: a CRC-checked record of the whole new CREG image, written from offset 0, then fsync;
2. the hive: the image in place from offset 0, truncated to its size, then fsync;
3. the log: truncated to 0, then fsync.

A load whose log holds a valid record (an interrupted step 2) writes that image to the hive first
(steps 2 and 3), as NT recovers a hive from its log; a torn log (an interrupted step 1) is truncated
and the hive is used as it is.

**When.** By the hives' lazy rule (`wr_lazy_due`: 2000 ms after the first change, later while requests
flow, at most 10 s), by `wr_flush` (RegFlushKey, the broker's orderly stop, shutdown) and at
RegUnLoadKey (a failed write keeps the hive loaded with its changes and returns 1016; NT's CmUnloadKey
ignores the flush status, here the data is kept). The LOADED.CRG record of round 2 stays, for a restart
of the broker: it now holds *every* loaded hive (so whether a hive survives a broker restart does not
depend on when it was last written), and each commit writes the record first and the hive files after
it, so what a restart mounts again is never older than a file. A hive restored after a broker restart
has no descriptor until its owner's RegLoadKey of the same file adopts it (the client hands new
descriptors) or its owner's RegUnLoadKey hands them (the service answers `W32R_HIVE_REOPEN` with the
recorded path). The round-2 client write-back by path is gone.

**Path swap.** The descriptor names the file object the client opened. A rename of the file and a new
file at the old path after the load do not change what the service writes.

### 9.3 Design (decision 2: restored hives do not survive a real boot)

LOADED.CRG version 2 records the boot identity of the start that wrote it (the kernel's boot counter,
`ciuki_recovery_status().boots`, as fx-schtasks's `st_boot_identity`; given to the service by the broker
at start, `wr_init_secure_at`). At start the service restores the recorded hives only when the record
was written in this boot (a broker restart). A record of an earlier boot is dropped: nothing is mounted,
the record is cleared at once and a log line names the count, as Windows has no loaded hive after a
restart. An unknown identity (0: no valid recovery status, or a version-1 record of round 2) keeps the
round-2 behaviour and restores.

### 9.4 Decision 3: the H1 adapter's file attributes

The H1 adapter's file service (`tests/host/win32/installers/host_services.py`) now keeps the FAT
attributes as the kernel's VFS does (`src/kernel/proc/win32/files.c`, `src/kernel/proc/posixpath.c`,
`src/kernel/fs/fat.c`), per file object (it follows renames):
- SetFileAttributes stores `attributes & 0x27` (a folder keeps 0x10); GetFileAttributes and the find
  calls return them, 0x80 when none is set; a new file has the archive bit (0x20), or exactly the
  `flags & 0x27` given to CreateFile; a write or truncation sets the archive bit;
- a read-only file refuses an open for writing or deleting (5), DeleteFile (5) and a rename of it or
  onto it (5); CREATE_ALWAYS over a hidden or system file without the same bits is 5.

### 9.5 Implementation

| Part | Files |
| --- | --- |
| Kernel: call 101 operation 22 | `src/kernel/include/ciuki/abi.h` (`CIUKI_SECURITY_SERVICE_FILE` = 22, `CIUKI_SECURITY_FILE_*`, `struct ciuki_security_file`), `src/kernel/proc/security.c` (`service_file_call`: record checks, pinned argument and output pages before a TAKE installs a descriptor), `src/kernel/proc/channel.c` (two slots per service link, `channel_security_file_put`/`_take`, released in `channel_release`, never in the per-exchange discard: a final file close may yield), `src/kernel/proc/fdtable.c` (`file_handover_object`: a FAT file node only), `src/kernel/proc/win32/objects.c` (`w32_file_description`), `src/kernel/include/ciuki/files.h`, `security.h` |
| Broker | `apps/registry/broker.h` (`rb_authority.take_file`), `kernel_adapter.c` (TAKE on the accepted endpoint), `broker.c` (binds `wr_server.handed.take` to the link being served), `main.c` (`wr_init_secure_at` with `ciuki_recovery_status().boots`) |
| Service | `apps/w32srv/hive.inc` (handed files, log record, recovery, writes, adoption, `W32R_HIVE_REOPEN`, LOADED.CRG version 2), `registry.h` (`struct wr_handed`, `wr_file_hive.file/log/recorded`, `wr_init_secure_at`), `registry.c` |
| Protocol | `sdk/win32/include/w32/server.h` (`W32R_HIVE_REOPEN` = 2, `W32R_HIVE_SLOTS` = 2; LOAD/UNLOAD text) |
| Client | `sdk/win32/advapi32/registry_hive.c` (opens hive and log read/write with `FILE_SHARE_READ | FILE_SHARE_DELETE`, read-only attribute cleared for the open and restored, renames of read-only files as Windows does, the log follows the hive in RegReplaceKey, a new file supersedes a stale log), `rpc.c` (`w32r_hive_exchange`), `sdk/win32/ntdll/server.c` + `registry_broker.h` (`w32_registry_hive_exchange`: connect, GIVE both slots, request, one reconnect when the link is gone), `ntdll.def`, `scripts/win32/facades.py` |
| H1 adapter | `tests/host/win32/wine/h1_transport.c` (third gate hook), `upper_h1.c`, `tests/host/win32/installers/h1_services.c/.h` (request kind 8), `host_services.py` (kind 8, FAT attributes), `service_bridge.c` (`installer_service_hive`, take hook) |

The record and protocol numbers: call 101 operation 22 is the next free one after 21
(`CIUKI_SECURITY_REMOTE_SESSION_QUERY`, this branch and the integration head; `main` stops at 14). No new
W32R request (`W32R_HIVE` = 28 unchanged); the H1 adapter's request kind 8 is the next free one (1-7 taken).
The H13 census maps operation 22 (`tests/host/security/policy_census.py`), its range and the unknown-operation
probe (now 23, `tests/host/security/system_services_test.c`) follow.

**Kernel semantics checked against the VFS.** The FAT read-only attribute is checked when a file is opened for
writing (`posixpath.c` px_open: EACCES), not per write (`fdtable.c` description I/O checks the description's
mode and frozen rights): an open made while the attribute was clear keeps write access. CiukiOS's kernel refuses
to rename a read-only file (`posixpath.c` rename: EACCES), which Windows allows; ADVAPI32 clears the attribute
for its own renames (RegReplaceKey) and sets it again. The share mode is the description's (`deny = ~share & 7`),
so while the service holds a hive opened with `FILE_SHARE_READ | FILE_SHARE_DELETE` other opens for writing get
32 and a rename is allowed.

### 9.6 Host tests (round 3)

| Test | What it proves |
| --- | --- |
| `tests/host/security/registry_adapter_test.c` `test_service_file` (`test_win32_broker`) | Operation 22 through the real call-101 dispatcher and channel code with the production REGISTRY kernel adapter: the client end hands two files; the server end takes them through `rb_authority.take_file` (the same object, close-on-exec, its access mode) once per slot; a replaced or emptied slot and a closed link release them; EMFILE keeps the file; refused without a reference: a non-regular file, a free descriptor, a Win32 flag without the personality, bad flags/slot/action/version/size/access, a negative or non-channel endpoint, TAKE by the client end, GIVE by the server end, an ordinary channel, another process, bad argument records. |
| `tests/host/proc/files_test.c` `test_handover_source` | `fdtable.c file_handover_object` on real FAT32: a regular file's description is retained with its access mode (O_RDWR, O_RDONLY); a folder, `/dev/null`, a free or out-of-range descriptor and a Win32 handle (no personality) are refused; no reference is kept. |
| `tests/host/win32/kernel_core_test.c` `test_win32_handover` | `objects.c w32_file_description`: a Win32 file handle's description is retained; an event, a pseudo-handle, handle 0, an unknown and a closed handle give none. |
| `registry_hive_test.c` `lazy` | Decision 1: a Standard user's program loads a hive and never unloads it; nothing is written before the lazy deadline, the lazy write puts the change in the file, and a clean shutdown (`wr_flush`, end of the service) puts the later change in the file; after a new boot the hive is not mounted and a RegLoadKey finds both (independent CREG reader). |
| `registry_hive_test.c` `swap` | Decision 1: after the load another program moves the file away and puts a decoy at its path; the lazy write and the unload's write reach the moved file (independent CREG reader); the decoy is byte-for-byte unchanged. |
| `registry_hive_test.c` `boot` | Decision 2: the loaded hive comes back after a restart of the service in the same boot; at a new boot it is not mounted, the record is cleared at once (independent parser: version 2, boot 8, no hive) and logged; the cleared record mounts nothing at a later start; an unknown boot (0) restores, as in round 2. |
| `registry_hive_test.c` `atomic` | The NT order: a hive write cut after its log record fails the unload with 1016 and keeps the hive loaded; the log holds the whole new image (independent CRC check) and the next load after a kill completes the file from it and empties the log; a cut log record leaves the file unchanged and is cut at the next load; a failed then a good unload; a new RegSaveKey file supersedes a valid stale log of its name; a log that cannot be opened (a folder) is left out and the hive is written in place. |
| `registry_hive_test.c` `persist` (updated) | Round 2's killed-broker case on the round-3 service: the lazy commit writes the record (version 2, boot 7) *and* the hive files; after the kill the next start mounts both hives without files; another user can neither read, unload nor adopt; the owner adopts with new files, an administrator's unload of the restored HKLM hive answers `W32R_HIVE_REOPEN` and the client hands the files; RegFlushKey, orderly stop and the torn-slot fallback as before. |
| `registry_hive_test.c` `errors`, `concurrent`, `wine`, `roundtrip`, `import`, `secure`, `replace`, `attributes` | As in rounds 1-2 on the handed-file transport, plus: a LOAD without a handed file (87), with one opened for reading only (5), on a service without the transport (120); UNLOAD flags 1 without files (87); refused requests keep no file; RegReplaceKey of a loaded hive renames its read-only file and its log, and the service's descriptors follow the backup. Every case checks that no descriptor is left after the service ends. |
| `tests.host.win32.installers.test_xf5hive` | `XF5HIVE.EXE` on the H1 adapter with no exemption: `PASS xf5hive 35 checks` (the hand-over through H1's ntdll transport, the FAT attributes, the read-only DeleteFile refusal, the log file removed). |

Mutation checks (each restored, log `build/host/xf5/r3/mutations*.log`):

| Change | Fails |
| --- | --- |
| the service does not keep the handed files at load | `lazy`, `swap` (the unload then reopens by path and writes the decoy) |
| no log record before the hive write | `atomic` |
| no log recovery at load | `atomic` |
| no boot check at restore | `boot` |
| no record before the files | `persist` |
| ADVAPI32 does not open a read-only hive for writing | `wine`, `attributes` |
| a new file does not supersede a stale log | `atomic` |
| kernel: the server end may give | `test_production_registry_adapter` |
| kernel: pending files not released at link close | `test_production_registry_adapter` |

### 9.7 Results, limits and open items

Results: `build/codex/xf5-report.md` (exact commands and exit codes; logs in `build/host/xf5/r3/`).

Limits of this design, recorded for review:
- **The `.LOG` file is visible.** A loaded hive gets `<file>.LOG` (hidden) beside it, as on NT; Windows 9x
  writes no log. A Windows 9x program sees one more hidden file in that folder.
- **A stale log and a replaced file.** A CREG file has no sequence numbers to tell a stale log from a cut
  write. A valid log is applied at the next load. A new RegSaveKey/RegReplaceKey file supersedes the log of
  its name, but a hive file replaced by other means (a copy over it) after a crash cut its write would get
  the log's image. NT checks the primary's base-block sequences instead.
- **A hive restored after a restart of the service** has no files until its owner hands them again. Its
  RegUnLoadKey (`W32R_HIVE_REOPEN`) opens the recorded path in the unloading process's own view. For an
  HKLM hive another administrator may unload it, and that administrator's view may resolve the path to
  another file it can write: the hive is written there, with that account's rights. Changes made to a
  restored hive before it is handed its files again are lost at a new boot.
- **The kernel refuses to rename a read-only file** (`posixpath.c`), which Windows and MS-DOS allow.
  ADVAPI32 works around it for its own renames. Other programs that rename a read-only file get 5 on
  CiukiOS. This is a kernel deviation outside this item.
- **A failed write at RegUnLoadKey keeps the hive loaded** (1016). NT unloads anyway and ignores the
  status; here the changes are kept.
- **Descriptors.** Each loaded hive holds two descriptors in the broker (128 per process). When none is
  free, RegLoadKey returns 4 (ERROR_TOO_MANY_OPEN_FILES).

Open (unchanged from round 2): Windows 98 acceptance of the CREG files written here; the guest run of
`XF5HIVE.EXE` (now `PASS xf5hive 35 checks`, `XF5HIVE.DAT.LOG` removed with the file); the QEMU checks of
RegReplaceKey's next-start replacement and of the boot rule (a restart of the registry service versus a
reboot).
