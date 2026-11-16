# fx-installers: Windows 9x installer calls against Windows 98 behaviour

Date: 2026-11-16. Host evidence only (no QEMU, no image build), worktree
`wt/fx-installers`. Report with commands and exit codes:
`build/codex/fx-installers-report.md`.

## Sources

- Wine `dlls/kernelbase/version.c` (`GetVersion`: `(platform ^ 2) << 14`,
  build only on NT) and `dlls/ntdll/version.c` (Windows 98 SE:
  4.10, `0x040A08AE`, `" A "`); Microsoft Learn
  [GetVersion](https://learn.microsoft.com/en-us/windows/win32/api/sysinfoapi/nf-sysinfoapi-getversion);
  Microsoft KB 189249 ([mirror](https://mskb.pkisolutions.com/kb/189249));
  the old MSDN OSVERSIONINFO text "Windows Me/98/95: the low-order word
  contains the build number … the high-order word contains the major and
  minor version numbers" (quoted in the DbgHelp `MINIDUMP_SYSTEM_INFO` page).
- Microsoft KB 231497, "Understanding and Using GetDiskFreeSpace and
  GetDiskFreeSpaceEx" ([archive](https://ftp.zx.net.nz/pub/Patches/ftp.microsoft.com/MISC/KB/en-us/231/497.HTM)).
- Microsoft Learn [VerInstallFile](https://learn.microsoft.com/en-us/windows/win32/api/winver/nf-winver-verinstallfilea)
  (remarks: temporary file left in the destination directory; the override
  deletes the old file and renames the temporary one), VerQueryValue ("works
  on 16-, 32-, and 64-bit file images"), GetFileVersionInfo (truncates to the
  buffer), LZOpenFile (retries the name with `_` as last character).
- Wine `dlls/version/version.c`, `dlls/version/tests/info.c`
  (`test_VerQueryValue_EmptyData`, `test_VerQueryValueA`),
  `dlls/kernel32/lzexpand.c` (`LZEXPAND_MangleName`), `dlls/kernel32/profile.c`
  (`PROFILE_Find`/`PROFILE_DeleteKey`: only the first duplicate key),
  `dlls/shell32/shlfileop.c` (wildcards, read-only cleared before delete),
  `dlls/shell32/shellpath.c` (`CSIDL_DESKTOP` in `SHGetFolderPath`),
  `dlls/shell32/shelllink.c` (`SetPath` strips quotes, `SetShowCmd` stores any value).
- Microsoft Learn [CreateFile](https://learn.microsoft.com/en-us/windows/win32/api/fileapi/nf-fileapi-createfilea)
  (`OPEN_ALWAYS` on an existing file succeeds with `ERROR_ALREADY_EXISTS`),
  [SHGetFolderPath](https://learn.microsoft.com/en-us/windows/win32/api/shlobj_core/nf-shlobj_core-shgetfolderpatha)
  (`S_FALSE` for the ANSI function, `E_FAIL` for the Unicode one),
  [SHFILEOPSTRUCT](https://learn.microsoft.com/en-us/windows/win32/api/shellapi/ns-shellapi-shfileopstructa)
  (wildcards in `pFrom`, `FOF_FILESONLY`).
- Windows 98 Resource Kit (owner media, `build/rskt/wrkappd_3.htm`): the batch
  INF `wininit.ini,DIRNUL` example, already implemented by f5-07B.

## Decisions implemented

| Area | Before | After |
| --- | --- | --- |
| `GetVersion` | `0x88AE0A04` (bit 30 clear reads as Win32s; MSVC `_osver` 0x08AE) | `0xC0000A04`; NT shims pack the build (`0x05650004` for NT 4.0) |
| `GetVersionExA` | build `2222`; `OSVERSIONINFOEX` accepted on Windows 98 | build `0x040A08AE`; EX size refused (87) unless a shim reports NT; `GetVersionExW` fills its EX tail itself for the reused Wine DLLs |
| `VerInstallFileA/W` | compressed source compared without expansion (no check); conflicts returned without a temporary file; `szTmpFile` always empty | source expanded into `VERxxxx.TMP` in the destination directory, compared there; `VIF_TEMPFILE` with the name; override call renames it; `VIF_WRITEPROT`, `VIF_BUFFTOOSMALL`, `VIF_CANNOTDELETE/RENAME/DELETECUR`; old copy in `szCurDir` deleted unless `VIFF_DONTDELETEOLD`; W returns the temporary name |
| Version resources | PE only; short buffer refused; copied blocks lose A strings; empty value pointer wrong; missing key error 1814 | NE `RT_VERSION` read and queried (A in place, W widened); truncation; copies converted through a bounded shared arena; empty value = key terminator; 1813 with outputs untouched |
| `LZOpenFileA` | no compressed-name retry; `OF_PARSE`/`OF_DELETE` sent to the decoder | retries `X.DL_` for `X.DLL`; those modes return `OpenFile`'s result |
| `GetExpandedNameA` | changed names without an extension; dropped a trailing dot | only compressed names with an extension change |
| `WritePrivateProfileStringA` | every duplicate key dropped | only the first match replaced or deleted (WININIT.INI `NUL=` lines survive) |
| `CreateFileA` `OPEN_ALWAYS` read | refused on CD (19) and protected files (5) | opens an existing file (`ERROR_ALREADY_EXISTS`); creating a missing one stays refused |
| `CreateProcessA` | `cb != 68` refused (87); any `lpDesktop` refused (120) | both ignored, as Windows 98 |
| `SHFileOperationA` | no wildcards; read-only files stop a tree delete; every copy/move asks | `*`/`?` in the file-name position, `FOF_FILESONLY`; read-only cleared before delete/overwrite; asks only before a delete or a replacement |
| `SHGetFolderPath` | `CSIDL_DESKTOP` refused; W returned `S_FALSE` | desktop path; W returns `E_FAIL` |
| `IShellLink` | description over 63 bytes refused; `SetShowCmd` only 1/3/7; quoted `SetPath` stored with quotes | description cut at a UTF-8 boundary; any show value mapped to normal/maximized/minimized; quotes stripped |

## Checked and unchanged

`GetDiskFreeSpace` (KB 231497: 2 GB and 65,536-cluster caps with the
sectors-per-cluster adjustment; root with trailing backslash),
`GetDiskFreeSpaceEx` (any directory, 64-bit values), empty CD/floppy drives
(`ERROR_NOT_READY`, fx-emptydrive), WININIT.INI `[rename]`/`[DIRNUL]` replay and
RunOnce (f5-07B), Program Manager DDE commands, App Paths for `ShellExecute`,
`RegDeleteKey` recursive as on 9x, `ExitWindowsEx` → restart consent,
`MoveFileEx` failing with 120 (installers write WININIT.INI), GetTempFileName,
running images readable while running (snapshot loader).

## Open items (lead decisions)

1. DOS programs, `.BAT`, `.COM` and `.PIF` started by `CreateProcess`/`WinExec`/
   `ShellExecute` are refused with 193; Windows 98 runs them in a V86 VM
   (self-deleting uninstaller batch files, `command.com /c`, `ATTRIB`).
2. `DeleteFileA` of a file another handle holds open fails with 32; Windows
   95/98 deleted it (old MSDN remark, not re-verified online).
3. `GetTempPathA` in a profile session is a long path with spaces under
   `Profiles\…\Local Settings\Temp`; Windows 98 uses `C:\WINDOWS\TEMP\`.
   A short-name (8.3) answer keeps sec-user-05's per-user directory.
4. `shfolder.dll` is not staged (Wine's two-export forwarder exists in the
   pinned tree); programs importing it statically fail to load.
5. Microsoft-format `.lnk` files (shipped on media or copied by file groups)
   are not read; links are written in the private CIUKLNK format.
6. `RemoveDirectoryA` of another process's current directory answers 170
   instead of 32; `GetVolumeInformation` sets `FILE_READ_ONLY_VOLUME` on CDs,
   a flag Windows 98 never reports.
7. Windows Installer stays refused on this base; fx-msi carries it.
