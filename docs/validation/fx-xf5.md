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
