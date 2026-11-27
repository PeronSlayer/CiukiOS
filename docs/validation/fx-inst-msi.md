# fx-inst-msi — Windows Installer 2.0 through the reused Wine 10.0 MSI

Directive `docs/directives/fx-inst-msi.md` (lane 3 of fx-instcensus). Host evidence only; the QEMU case
`acc-installer-msi` and the hardware run stay with the lead. This record concerns Windows Installer as it ran on
Windows 95/98/ME (the InstMsiA 2.0 redistributable); Windows NT's service-based installer and NTVDM are not involved.

## Sources

| Fact | Source |
| --- | --- |
| Windows Installer 2.0 redistributable = 2.0.2600.2 | Microsoft Learn, [Released Versions of Windows Installer](https://learn.microsoft.com/en-us/windows/win32/msi/released-versions-of-windows-installer); the private InstMsiA 2.0 payload (`legacy/local/installers/msi-redist/`, read only): msi.dll, msiexec.exe, msihnd.dll, msimsg.dll, msisip.dll 2.0.2600.2, mspatcha.dll 5.1.2600.0 |
| Version checks a bootstrapper makes | Microsoft Learn, [Determining the Windows Installer Version](https://learn.microsoft.com/en-us/windows/win32/msi/determining-the-windows-installer-version) (file version of msi.dll, DllGetVersion); InstMsiA's own `msiinst.exe` debug trace on H1 (below): it compares msi.dll, msihnd.dll, msimsg.dll, msisip.dll, msiexec.exe and mspatcha.dll in the system folder with its own |
| `InstallerLocation` | Microsoft Learn, [Instmsi.exe](https://learn.microsoft.com/en-us/windows/win32/msi/instmsi-exe); Wine 10.0 `loader/wine.inf.in` line 382 |
| `.msi`/`.msp` verbs | Wine 10.0 `loader/wine.inf.in` lines 275–322 (`Msi.Package` Open/Repair/Uninstall, `Msi.Patch` Open) |
| AdminUser/Privileged | Microsoft Learn [AdminUser](https://learn.microsoft.com/en-us/windows/win32/msi/adminuser) and [Privileged](https://learn.microsoft.com/en-us/windows/win32/msi/privileged): set when the user has administrator privileges; Windows 95/98 has no privilege distinction, so every user qualifies (a statement that 9x always sets AdminUser is attributed to the old MSDN text, not re-verified here) |
| VersionMsi | Microsoft Learn [VersionMsi](https://learn.microsoft.com/en-us/windows/win32/msi/versionmsi); Windows Installer logs print it with two minor digits ("5.00") |
| Custom actions run out of process from 2.0 | Microsoft TechNet, [New Features and Design Changes in Windows Installer 2.0](https://technet.microsoft.com/en-us/library/bb457094.aspx); Wine 10.0 `dlls/msi/custom.c` (`msiexec -Embedding`) |
| Add/Remove entry of a product | Wine 10.0 `dlls/msi/action.c` `ACTION_RegisterProduct` (`WindowsInstaller`=1, `UninstallString`=`MsiExec.exe /I{ProductCode}` unless `ARPNOMODIFY`, REG_EXPAND_SZ written without a terminator); Microsoft Learn [Uninstall Registry Key](https://learn.microsoft.com/en-us/windows/win32/msi/uninstall-registry-key) |
| Parent-handle rights on relative key opens | Wine 10.0 `server/registry.c` `create_key`/`open_key` (`get_hkey_obj(parent, 0)`) |
| MD5 | [RFC 1321](https://www.rfc-editor.org/rfc/rfc1321) (appendix A.5 vectors); Wine 10.0 `dlls/msi/msi.c` `struct md5_ctx` |
| SID strings | Microsoft Learn [ConvertSidToStringSidW](https://learn.microsoft.com/en-us/windows/win32/api/sddl/nf-sddl-convertsidtostringsidw), [SID Components](https://learn.microsoft.com/en-us/windows/win32/secauthz/sid-components) |
| CRC-32 | Wine 10.0 `dlls/ntdll/rtl.c` `RtlComputeCrc32`; check value 0xCBF43926 |
| QS_ALLINPUT in Wine 10.0 | Wine 10.0 `include/winuser.h` (QS_RAWINPUT 0x400, QS_TOUCH 0x800, QS_POINTER 0x1000 in QS_INPUT: QS_ALLINPUT = 0x1CFF) |
| Python 2.4 package | <https://www.python.org/ftp/python/2.4/python-2.4.msi>, MD5 e9fe1fcd… as listed on <https://www.python.org/download/releases/2.4/>; PSF licence |

## What was ported

The whole Wine 10.0 Windows Installer, as reused upper code with the existing recipe (`scripts/win32/wine_upper.py`,
`config/wine-upper.json`, two identical builds, H0 binding and H1 DllMain evidence, `record-evidence`):

- `msi.dll` — every upstream unit (database, SQL, tables, streams/storages, summary information, costing, file,
  registry, shortcut, COM/typelib/font/ODBC/service actions, custom actions of every type, patching, transforms,
  automation, dialogs). Base 0x74B00000.
- `msiexec.exe` — front end and custom action server, installed as `C:\WINDOWS\SYSTEM\MSIEXEC.EXE`.
- `mspatcha.dll` (PA19 deltas), `odbccp32.dll` (ODBC setup), `msimsg.dll`, `msisip.dll` — the rest of InstMsiA's set.
- `msihnd.dll` — not part of Wine (Wine draws the UI inside msi.dll): an authored, export-free identity DLL with
  InstMsiA's version, built as the DirectSetup identity is (`scripts/win32/msi.py build_identity`).

`MSI.DLL`, `MSPATCHA.DLL`, `ODBCCP32.DLL`, `MSIMSG.DLL`, `MSISIP.DLL` and `MSIHND.DLL` are also copied to
`C:\WINDOWS\SYSTEM` by the image (`upper_dlls.SYSTEM_DIRECTORY_DLLS`), where bootstrappers look for them.

## Changes to upstream (patch `0041-msi-windows-installer-2.patch`)

1. MSI, MSIEXEC, MSPATCHA, ODBCCP32, MSIMSG, MSISIP link the system MSVCRT (as 0004).
2. MSI's helpers for URL sources, Win32 assemblies, BindImage, patch deltas, ODBC setup and signatures are delay imports;
   MSISIP's CRYPT32 import (SIP registration only) too. Absent DLLs resolve to the CiukiOS W21 stub DLLs, which fail as
   Windows 98 without those components does (`upper_dlls.ABSENT_DELAYED`: sxs, imagehlp, wintrust, urlmon, crypt32 rows).
3. Windows Installer 2.0 identity: version resources 2.0.2600.2 (MSI, MSIEXEC; new for MSIMSG, MSISIP), DllGetVersion
   2.0.2600, the MsiServer `DllVersion` registry value, VersionMsi `2.00`, VersionDatabase `200`.
4. Windows 98 facts without NT-only calls: GetVersionExW instead of RtlGetVersion (Version9X 410, WindowsBuild 2222 —
   the low word of the 9x build number — ServicePackLevel 0), GetSystemInfo instead of GetNativeSystemInfo and
   IsWow64Process2, GetBinaryTypeW instead of NT section objects for custom action DLLs.
5. The custom action server starts with CreateProcessW (Windows 9x has no access tokens and no WOW64).
6. MSIMSG is linked as an ordinary (export-free) DLL instead of winebuild's data-only image so that it takes its fixed
   builtin base; an empty `msimsg.spec` is added.

Kept upstream on purpose: AdminUser/Privileged/MsiRunningElevated set (Windows 95/98 has no administrator
distinction; the CiukiOS kernel and registry still enforce the user's rights on every write, so a standard user's
per-machine install fails at its first protected write and rolls back); no refusal of schema > 200 packages (Wine accepts
them); advertised shortcuts are created as ordinary links to the key file and `MsiProvideComponentFromDescriptor`
stays a stub (rule `w21-msi`, text updated).

## CiukiOS core changes the engine needed (the defect classes)

| Class | Change | Regression test |
| --- | --- | --- |
| Refusal of Windows Installer by name | Removed from the kernel loader and spawn (`w32_refuse_image_name`), the PE loader (`locate`), ShellExecute (`refused`) and the desktop's launch classification; `.msi` is a document opened by its `Msi.Package` verb | `test_msi.RecipeTests.test_no_layer_refuses_windows_installer_by_name`; `kernel_test.c`; `shell_test.c` |
| Missing ADVAPI32 exports | `MD5Init/MD5Update/MD5Final` (md5.c); `ConvertSidToStringSidA/W` real (sidstring.c, was W21) | `advapi_msi_test.c` (RFC 1321 vectors, SID forms) |
| Missing NTDLL export | `RtlComputeCrc32` | `advapi_msi_test.c` (0xCBF43926) |
| STARTUPINFO.cb validation | CreateProcessW no longer requires `cb == sizeof` (CreateProcessA already did not; Wine's MSI passes a zeroed STARTUPINFOW for every EXE custom action) | `kernel32_unicode_test.c` |
| Wake masks of newer headers | MsgWaitForMultipleObjects(Ex)/GetQueueStatus accept QS_RAWINPUT/QS_TOUCH/QS_POINTER (no such input here) and treat QS_ALLPOSTMESSAGE as QS_POSTMESSAGE; before, Wine-built DLLs passing QS_ALLINPUT = 0x1CFF got WAIT_FAILED (MSI's EXE custom actions then read STILL_ACTIVE and failed; COMBASE's CoWaitForMultipleHandles is in the same class) | `user32_test.c` |
| Registry: rights on the parent handle | Opening/creating a key relative to a handle no longer needs KEY_CREATE_SUB_KEY on that handle (NT and Wine check the target, Windows 9x nothing); `wr_key_policy` still decides for the subject. Wine's MSI walks Registry-table paths with KEY_QUERY_VALUE\|KEY_SET_VALUE handles | H1 lifecycle (`type51-registry`) |
| Unterminated REG_SZ/REG_EXPAND_SZ in Add/Remove Programs | The desktop reads a string without its terminator as Windows readers do; MSI products no longer drop out of the list | `win32_adapter_test.c` |
| Uninstall of an MSI product | Add/Remove Programs runs `C:\WINDOWS\SYSTEM\MSIEXEC.EXE /X{ProductCode}` for `WindowsInstaller=1` entries (Windows 2000 behaviour; the UninstallString is the `/I` maintenance command); bare program names in an UninstallString (`MsiExec.exe`, `RunDll32`) resolve in SYSTEM, then WINDOWS, `.exe` appended — never the current or an unprivileged folder | `win32_adapter_test.c`, `v3_test.c` |
| Facade status of decided W21 exports | `facades-upper-coverage.json` reports an implemented export (ConvertSidToStringSidW, and the already implemented LookupPrivilegeValueW) as implemented | `wine_upper.py check` |

Registry: `apps/w32srv/msi_defaults.inc` (generated by `scripts/win32/msi.py render` from MSI.DLL's own WINE_REGISTRY
resources — COM classes, the `WindowsInstaller.Installer` type library — plus the verbs and the Installer key), installed
once by the w32srv component marker `Software\CiukiOS\Components\MSI`.

## H1 harness changes (test-only)

- byte-range locks (`W32_F_LOCK`/`W32_F_UNLOCK`) and `FILE_FLAG_DELETE_ON_CLOSE` as the kernel keeps them (OLE32
  structured storage: every compound file is locked; transacted storage creates a delete-on-close scratch file —
  MSI opens every package copy in TRANSACT mode);
- worker threads get a whole TEB (8 KiB): a Wine ERR/FIXME `debugstr` on a worker thread faulted in
  `__wine_dbg_strdup` with a one-page TEB;
- the H1 builtin store carries each reused PE's FILEVERSION (VERSION answers GetFileVersionInfo of a builtin from it)
  and the WSH engines when built (script custom actions);
- `cd_services.start` accepts `desktop=` (identical to fx-instcensus's fix);
- `census.py` opens `.msi` entries with `msiexec /i` and stages MSIEXEC.EXE and the script engines; new row `msi-python24`.

## Host evidence (this branch)

- Authored package (`tests/host/win32/msi/`): built by MSI.DLL's own table writer in H1 (CREATE TABLE/INSERT, Binary
  and `_Streams` objects, summary information, commit), installed by `MSIEXEC.EXE /i /qn`: embedded MSZIP cabinet,
  uncompressed source files, registry values, custom actions 51, 2, 50, 18 (deferred), 34 (deferred), a normal and an
  advertised shortcut, the Add/Remove entry (`WindowsInstaller`=1, `MsiExec.exe /I{…}`); removed by
  `MSIEXEC.EXE /X{ProductCode}` (files, folder, registry values, entry and shortcuts gone, the REMOVE="ALL" custom action
  ran). All checks pass.
- InstMsiA 2.0's own `msiinst.exe` (private payload, H1): with the engine staged in `C:\WINDOWS\SYSTEM` it compares its
  six files, finds every one "older or equal than existing" and exits 0 without writing anything. `instmsia.exe` as a
  whole still stops in IExpress's `wextract` before its first call (fx-inst-engines, lane 2).
- Python 2.4 (2004, lawful): opened as Explorer opens it (`msiexec /i`), the package runs its UI and execute sequences up
  to `UpdateEditIDLE`, a DLL custom action (type 1, msisupport.dll): the H1 adapter has no Win32 named pipes and no
  cross-process handle duplication for MSIEXEC's custom action server, so it ends with 1603 there. DLL custom actions
  (types 1, 17) are QEMU evidence until fx-inst-ikernel's H1 named pipes land; `test_dll_custom_actions_in_the_custom_action_server`
  runs them then.

## Host suites aligned with the change (2026-11-18)

Existing assertions that encoded the old behaviour were updated, each to the new fact, never loosened:

- `tests/host/win32/registry_test.c`/`test_registry.py`: ADVAPI32 now links `sidstring.c`; `ConvertSidToStringSidW` returns
  `S-1-5-32-544` for the administrators SID (it used to fail with 120), the W21 diagnostic count is 15 (was 16), and the
  facade-coverage check expects `implemented` for a decided W21 export that the decision record closes as an implemented core
  export (ConvertSidToStringSidW, LookupPrivilegeValueW).
- `tests/host/win32/kernel_loader_main.c`: the builtin store holds 59 images (MSIHND.DLL and the absent-DLL stubs SXS.DLL and
  IMAGEHLP.DLL added to the 56 of the previous record).
- `tests/host/desktop/win32_adapter_test.c`: a duplicate local (`one`) of the MSI Add/Remove case removed (it did not compile).
- `tests/host/win32/installers/expected.json`: the two `msiexec.exe` spawns of the ShellExecute `.msi` case, written from
  the registered `Msi.Package` Open command and from the explicit `MSIEXEC.EXE /i … /qn` call.

Failures present on the unmodified base commit 37bfc4f13 (an archive of HEAD with the same cached upper build, same
commands) and therefore not caused by this lane: `test_loader` heap mode (`runtime_tests.c:145`), `test_kernel32`
`test_windows98_version_identity` (`tests/host/win32/version_identity_test.c` exists on no tracked branch, only in a WIP
commit), `test_flow_fixtures.test_original_uninstaller_copies_launches_and_exits` (the NSIS copy leaves the second `NUL=`
line in `WININIT.INI`), `test_desktop.test_native_production_model` (`desktop_test.c:1027` `test_native_lease`).

## Open items and their owners

- `VERSION` answers any file named like a builtin (also `D:\mspatcha.dll`) from the builtin store — fx-inst-sysfacts.
- Builtin DLL files Windows 98 keeps in `C:\WINDOWS\SYSTEM` (msiinst also looks for `advpack.dll` there) — fx-inst-sysfacts.
- `wextract` stall of `instmsia.exe` — fx-inst-engines.
- H1 named pipes / cross-process DuplicateHandle — fx-inst-ikernel; QEMU covers DLL custom actions meanwhile.
