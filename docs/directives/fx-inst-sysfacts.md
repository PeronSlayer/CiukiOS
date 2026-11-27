# fx-inst-sysfacts — the Windows 98 SE system surface installers probe (DLLs, exports, version resources, registry facts)

- **Origin:** fx-instcensus lane 1 (plan `build/codex/fx-instcensus-plan.md`, census `docs/validation/fx-instcensus.md`).
  Owner 2026-11-18: installers of 1996–2004 games work family by family as on Windows 98 SE; no per-game fixes.
- **Implementer:** Claude (fx-instcensus Phase B) or Codex `gpt-6.1-sol`, effort `high`. Branch from the integration branch.
- **Not in scope (fx-wormsauto owns them):** the Internet Explorer and Shockwave presence facts (`Software\Microsoft\Internet Explorer`,
  `shdocvw.dll`/`urlmon.dll`/`wininet.dll` versions, Macromedia keys), Setup.now, VB5 autorun rendering, the IS5 `install.exe` chain.

## Measured blockers (H1 census, 2026-11-18)

- Inno Setup 4.2.7 and 5.2.3 (`isetup-*.exe`, the setup loader starts `is-*.tmp`): the setup program is refused at load,
  `REFUSE missing-export mpr.dll WNetGetUniversalNameA`. Every Inno Setup 2.0–5.x installer imports it statically
  (it is exported by the Windows 95/98 MPR), so no Inno Setup installer of the period starts.
- Then `REFUSE missing-export gdi32.dll LineDDA` for the same setup programs (Delphi VCL import).
- NSIS 2.46: `[win32] load SHFOLDER missing-dll` (Windows 98 SE ships `SHFOLDER.DLL` with IE 5; NSIS, Inno and the
  VB/VC redistributables load it for `SHGetFolderPathA`).
- Every CiukiOS-authored builtin answers `GetFileVersionInfo` with **0.0.0.0** (`kernel32`, `user32`, `gdi32`,
  `advapi32`, `version`, `lz32`, `mpr`, `ddraw`, `dsound`, `dinput`, `winmm`, `ole32` core, `shell32` placeholder, …);
  among the reused Wine DLLs `advpack`, `setupapi`, `combase`, `shcore` have no version resource either. Installers that
  compare versions (VerInstallFile, InstallShield `VerCompare`/`VerSearchAndUpdateFile`, Wise "Install File" with version
  check, Inno `restartreplace`/`sharedfile` with version info, DirectX checks of `ddraw.dll`, IExpress' advpack check) see
  an absent or ancient system and try to replace protected system DLLs.
- `version.dll` answers the builtin version for **any path whose base name is a builtin** (`sdk/win32/version/version.c`
  `builtin()`): a bundled `D:\REDIST\COMCTL32.DLL` reports the system's version, so source/destination comparisons are wrong.
- Registry defaults are written only into a **new** hive (`apps/w32srv/defaults.c ensure()`): a fact added later never
  reaches an installed system unless it goes through a component marker (`COMPONENT_INSTALL_AT`).

## Required

1. **Exports.** Every export of the Windows 98 SE `MPR.DLL` (Wine 10.0 `dlls/mpr/mpr.spec` as the name list; ordinals
   22–25 `MPR_Alloc/ReAlloc/Free`) exists: `WNetGetUniversalNameA/W` implemented after Wine 10.0 `dlls/mpr/wnet.c`
   (local drive → `ERROR_NOT_CONNECTED`; a mapped drive → `\\server\share\rest` from `WNetGetConnection`, both info levels,
   `ERROR_MORE_DATA` sizing), `WNetGetUserA/W`, `WNetGetProviderNameA/W`, `WNetGetNetworkInformationA/W`,
   `WNetGetResourceInformationA/W`, `WNetGetResourceParentA/W`, `WNetUseConnectionA/W`, `WNetSetConnectionA/W`,
   `WNetConnectionDialog1A/W`, `WNetDisconnectDialog1A/W`, `MultinetGetConnectionPerformanceA/W`, `WNetLogon/Logoff`,
   `WNetVerifyPassword`, `WNetClearConnections`, `MultinetGetErrorTextA/W` with their documented results; the rest W21 stubs
   (`ERROR_NOT_SUPPORTED`/120 as Windows 98 answers for an unsupported provider call). `SHFOLDER.DLL` exists as a builtin
   forwarding `SHGetFolderPathA/W` to `shell32` (Wine 10.0 `dlls/shfolder/shfolder.spec`). Then the same audit for every other
   system DLL a census installer loads (run `tests/host/win32/installers/census.py`; each `missing-export`/`missing-dll`
   record is a defect of the class, fixed in the DLL's builder with the Windows 98 SE export list as the reference).
2. **Version resources.** Every builtin carries a `VS_VERSION_INFO` with the version Windows 98 SE (4.10.2222 A, with
   DirectX at the level CiukiOS implements: 7.0a, `4.07.00.0716`, as `HKLM\Software\Microsoft\DirectX\Version` already says)
   reports for that file: one table, one generator used by every builder; `StringFileInfo` `FileVersion`/`ProductVersion`/
   `CompanyName`/`FileDescription`/`OriginalFilename` consistent. Reused Wine DLLs keep their own (higher) versions.
   `version.dll` answers the builtin version only for a system-directory path or a bare name; any other path reads the file.
3. **Registry facts.** The Windows 98 SE values installers read (`Windows\CurrentVersion` `ProductId`, `ProductName`,
   `Version`, `VersionNumber`, `SubVersionNumber`, `ProgramFilesDir`, `CommonFilesDir`, `SharedDLLs`, `Setup` key,
   `Shared Tools`, the DirectX `Version`/`InstalledVersion` pair) reach existing hives through a versioned component marker.
4. **Tests** that fail on the old code: host unit tests per item, the census harness rerun (Inno Setup must reach its
   first wizard page; NSIS must pass the SHFOLDER load), `tests.host.win32.test_*` suites green.

## Acceptance

Inno Setup 4.2.7 and 5.2.3 reach their wizard (`stage` `ui` or further) in `census.py`; no `missing-export`/`missing-dll`
record of a Windows 98 SE DLL in any census run; QEMU (lead): one Inno and one NSIS installer from the Setup CD to a
completed install on `qemu-t23`.

Estimate: 1 day.

## Status after the fx-instcensus Phase B pass (2026-11-18)

Done in `wt/instcensus`: MPR (88 exports), SHFOLDER.DLL, GDI32 `LineDDA`, the Windows 98 SE version table for every
builtin, `version.dll` system-path rule, the `Win98Facts` registry component, and the loader relocating a relocatable
application DLL whose preferred base lies in the builtin region (`COMCAT.DLL`, Inno's `_shfoldr.dll`; was
`image-address-range`). Remaining unresolved imports of Windows 98 SE system DLLs found by an offline import closure
of every image the census installers unpacked (to finish in this lane, each with the Windows 98 SE behaviour):
- GDI32: `GetGraphicsMode`, `SetGraphicsMode`, `GetWorldTransform`, `SetWorldTransform`, `ModifyWorldTransform`
  (exported by Windows 98; GM_ADVANCED and world transforms are not supported there, so they fail),
  `GetEnhMetaFileA`, `GetICMProfileA` (Acrobat Reader 5 `Agm.dll`, `AceLite.dll`, `pdf.ocx`);
- USER32: `CharNextExA` (NSIS `makensis.exe`), `DrawAnimatedRects` (DirectX 8.1 `setupapi.dll`);
- WINSPOOL.DRV: `GetPrinterDriverDirectoryA`, `DeletePrinter`, `DeletePrinterDriverA`, `DeletePortA`,
  `DeleteMonitorA` (Acrobat's uninstaller, DirectX 8.1 `setupapi.dll`);
- URLMON (`CreateAsyncBindCtx`, `HlinkNavigateString`, `IsAsyncMoniker`): Internet Explorer surface, fx-wormsauto.
