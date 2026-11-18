# fx-instcensus — installer families of 1996–2004 games: census, Windows 98 SE probes, CiukiOS measurement

Directive: `docs/directives/fx-instcensus.md` (owner, 2026-11-18). Host evidence only (the H1 adapter); QEMU and
hardware evidence stay with the lead. The plan and the lane directives are `build/codex/fx-instcensus-plan.md` and
`docs/directives/fx-inst-*.md`.

This record concerns Windows 95/98 Win32 installers and their 16-bit stubs on the Win16 host; Windows NT's NTVDM is
not involved anywhere.

## Method

- `tests/host/win32/installers/census.py` runs one installer per family, unmodified, as i386 PE code in the confined H1
  adapter (`h1_game.c` game-exec mode) with the production DLLs of this tree (`build/apps/win32`, the qualified reused
  Wine DLLs of `build/win32/upper/pe`). The installer's own folder is a read-only `D:` (a CD or download folder), `C:` is a
  scratch tree deleted after the run, every idle dialog gets Enter (`defaults=4000,60`). It records only CiukiOS's own
  records (`REFUSE`, `FAULT`, `[win32]`), the spawned image shapes, window/dialog/frame counts, the number and size of
  written files; no installer text, title or file name is kept.
- Static: `scripts/win32/import_closure.py` (PE import closure of every top-level and already-extracted installer PE
  against the builtins, the qualified Wine DLLs first), and `scripts/win16/closure.py` for NE stubs.
- Inputs, all untracked: lawful downloads in `legacy/local/installers/<id>/` of the main checkout, each with a
  `<file>.receipt.json` (URL, size, SHA-256, licence reason); the f5-17A workloads in `build/downloads/win32/`; the owner's
  media `legacy/local/worms-cd`, `legacy/local/win32-play`. None of them is executed on the host.

| Sample (`legacy/local/installers/`) | Family (static signature) | Source |
| --- | --- | --- |
| `inno-4/isetup-4.2.7.exe` | Inno Setup 4.2.6 setup data | https://files.jrsoftware.org/is/4/isetup-4.2.7.exe |
| `inno-5/isetup-5.2.3.exe` | Inno Setup 5.2.3 | https://files.jrsoftware.org/is/5/isetup-5.2.3.exe |
| `nsis-2/nsis-2.46-setup.exe` | NSIS 2.46 | https://downloads.sourceforge.net/project/nsis/NSIS%202/2.46/nsis-2.46-setup.exe |
| `wise-python22/Python-2.2.exe` | Wise Installation System 32-bit | https://www.python.org/ftp/python/2.2/Python-2.2.exe |
| `msi-redist/instmsia.exe` | IExpress + Windows Installer 2.0 for 9x | Microsoft download (Wayback copy, see receipt) |
| `vb6-runtime/vbrun60sp6.exe` | IExpress + advpack INF | archive.org copy of the Microsoft redistributable |
| `dx81/DX81Redist.exe` | WinZip SE + DirectX 8.1 DXSETUP | Microsoft download (Wayback copy) |
| `dx9c/directx_dec2006_redist.exe` | DirectX 9.0c (Dec 2006) redistributable | archive.org |
| `ar30-16/AR16E30.EXE` | InstallShield 3 16-bit self-extractor | archive.org |
| `ar30-32/AR32E30.EXE` | InstallShield 32-bit self-extractor + NE stub | archive.org |
| `ar40/ar40por.exe`, `ar505/RP505ENU.EXE` | InstallShield 5.x / 5.5–6 self-extractors | archive.org |
| `isexpress2/isx2.exe` | InstallShield Express 2 product setup | archive.org |
| `setupfactory3/SUF310.ZIP` | Setup Factory 3.1 (not yet unpacked) | archive.org |

Workloads reused (`build/downloads/win32/`): Wise (`hluplink.exe`), InstallShield 5 PE stub (`h3demo.exe`, `Version 1.10`,
`InstallShieldSetup30`), IExpress + Microsoft game setup (`MSAoE.exe`), WinZip SE + vendor setup (`UTDEMO348.EXE`,
`RCTYCOON.EXE`), vendor installers (`jazz2swf.exe`, `Total Annihilation.exe`), MindVision VISE (`Q3ADemo.exe`), Blizzard CD
setups (Diablo, StarCraft shareware), IS5 NE stub (Worms Armageddon demo).

## Installer families and what each needs from Windows 98 SE

| Family | Structure | System facts and APIs it probes |
| --- | --- | --- |
| InstallShield 3 | NE `SETUP.EXE` + `_INST16.EX_`/`_SETUP.LIB` (16-bit engine), `_ISDEL` | Win16 KERNEL/USER/GDI, DDEML to `PROGMAN`, `WIN87EM`, `VER.DLL VerInstallFile`, `WIN.INI`/`SYSTEM.INI` |
| InstallShield 5.x | NE or PE stub + `_INST32I.EX_` (Stirling archive) → 32-bit engine, `_SETUP.DLL`, `SETUP.INS` | `docs/design/installshield5-bootstrap.md`; `GetVersionEx`, `GetDiskFreeSpace`, version resources of system DLLs, `_delis43.ini`, progman DDE or IShellLink, `RunOnce` |
| InstallShield 5.5/6/7 | PE `Setup.exe`, `data1.cab`/`.hdr`, `IKernel.exe` local COM server, `iscript.dll`, `ctor.dll`, `objectps.dll` | DCOM local-server activation and marshalling, `HKLM\Software\InstallShield`, Common Files, `_ISREG32`; IS7 MSI front end needs Windows Installer |
| InstallShield Express | 32-bit engine with its own `.iwz` script | as IS5 |
| Wise (16/32) | stub + `WISE0001.DLL`/`GL*.TMP` engine, `UNWISE.EXE` | version resources, `SharedDLLs`, `WININIT.INI` replace, progman DDE, fonts |
| MS Setup Toolkit / ACME | `SETUP.EXE` + `_MSSETUP.EXE`, `SETUP.LST`, `MS*STF.DLL`; ACME `ACMSETUP.EXE` + `.STF/.INF` | Win16 (VB3/4-16, Office 4.x) or Win32 ACME: `VerInstallFile`, `SharedDLLs`, `WININIT.INI`, registry |
| Windows Installer 1.x/2.0 | `instmsia.exe` (IExpress) + `msiexec`, `*.msi` | `msi.dll` version, `Installer` key, custom actions, IShellLink |
| Inno Setup 1.3–5.x | loader `setup.exe` → `is-XXXXX.tmp\setup.tmp` | `MPR WNetGetUniversalNameA` (static import), `SHFOLDER SHGetFolderPathA`, `GetVersionEx`, `MinVersion`, file versions, `RunOnce`, `MoveFileEx` → `WININIT.INI` on 9x |
| NSIS 1.x/2.x | single PE, compressed data block, CRC of its own image | `SHFOLDER` (`SHGetFolderPathA`), `GetTempFileName`, self `CreateFile`/`ReadFile`, IShellLink, Uninstall key |
| Setup Factory 3–6, Ghost, Gentee | single-PE engines with their own archive | file APIs, IShellLink, registry |
| IExpress / WinZip SE / PKSFX | self-extractor running an INF (advpack `LaunchINFSection`) or a vendor `setup.exe` | `advpack.dll` version, `GetDiskFreeSpace`, temp folder, `RunOnce`, reboot query |
| Custom autoruns (VB5/VB6, Delphi, MFC, Director) | `autorun.inf` → menu program → `setup.exe` | VB runtimes (`MSVBVM50/60.DLL`), `ShellExecute`, IE/Shockwave presence (fx-wormsauto) |
| DirectX redistributables | `DXSETUP.EXE` + `DSETUP.DLL` + cabinets | `HKLM\Software\Microsoft\DirectX\Version`, `DirectXSetupGetVersion`, `ddraw.dll` version |

## Windows 98 SE values (reference)

| Fact | Windows 98 SE | CiukiOS before this lane | Source |
| --- | --- | --- | --- |
| `GetVersionEx` | 4.10, build 0x040A08AE (2222), platform 1, `szCSDVersion` " A " | same (fx-installers) | Microsoft OSVERSIONINFO; KB 189249 |
| `GetVersion` | 0xC0000A04 | same | Wine `dlls/kernelbase/version.c` |
| `Windows\CurrentVersion` `VersionNumber`/`SubVersionNumber` | 4.10.2222 / " A " | same | — |
| DirectX `Version` | 4.06.03.0518 (6.1a as shipped); CiukiOS implements 7.0a | 4.07.00.0716 | KB 179113; https://hardwaresecrets.com/directx-versions/ |
| ComCtl32 | 5.80 (98 SE / IE 5.0) | 5.81.4704.1100 (Wine) | Microsoft "Common Control Versions" (https://learn.microsoft.com/en-us/windows/win32/controls/common-control-versions, `_WIN32_IE` table) |
| Shell32 | 4.72 | 6.0.2900.6242 (Wine) | MSDN "Shell and Common Controls Versions" |
| Internet Explorer | 5.00.2614.3500 | not reported | KB 164539 — **fx-wormsauto owns the IE facts** |
| `kernel32`/`user32`/`gdi32`/`mpr`/`version`/`lz32` FILEVERSION | 4.10.2222 | **0.0.0.0** | Geoff Chappell's KERNEL32 version tables (https://www.geoffchappell.com/studies/windows/win32/kernel32/history/) |
| `advapi32` | 4.80 | **0.0.0.0** | Chappell ADVAPI32 tables |
| `ddraw`/`dsound`/`dinput`/`dplayx` | the DirectX level's file version | **0.0.0.0** (`dplayx` Wine 5.3) | KB 179113 |
| `advpack`/`setupapi` | 5.00.2614.3500 / 5.00.2134 (IE 5) | **0.0.0.0** (Wine PEs without resource) | — |
| `MPR.DLL` exports | full set incl. `WNetGetUniversalNameA/W` | 27 names, no `WNetGetUniversalName*` | Wine 10.0 `dlls/mpr/mpr.spec`; Microsoft Learn `WNetGetUniversalNameA` |
| `SHFOLDER.DLL` | present (IE 5) | **absent** | Wine 10.0 `dlls/shfolder/shfolder.spec` |
| `GetDiskFreeSpace` | capped at 2 GB per the 9x rule; `GetDiskFreeSpaceEx` exact | fx-installers | Microsoft GetDiskFreeSpace remarks |

## Measured on CiukiOS (H1, 2026-11-18, this branch before Phase B, harness fixes below applied)

`stage`: `started` (no window drawn), `ui` (a window or dialog drawn), `copied` (files installed outside TEMP and
WINDOWS), `completed` (exit 0 with installed files). Every idle dialog gets Enter (`defaults=4000,60`), so a run that
stops at a page whose default button is Cancel or Back ends there; the stage is a lower bound of what an interactive
user reaches. Process images are shown with the vendor part masked; exit `None` = still running at the time limit.

| id | stage | s | processes (image exit dialogs frames) | files (temp / Program Files / links) | CiukiOS records |
| --- | --- | ---: | --- | --- | --- |
| inno-4 | started | 7.6 | *.2.7.exe 1 - 0; *.tmp 1 - 0 | 0 (0 / 0 / 0) | `[win32] load mpr.dll missing-export:WNetGetUniversalNameA`; `REPORT action=2 reason=0x00000005`; `REFUSE missing-export mpr.dll WNetGetUniversalNameA` |
| inno-5 | started | 2.4 | *.2.3.exe 1 - 0; *.2.3.tmp 1 - 0 | 0 (0 / 0 / 0) | `[win32] load mpr.dll missing-export:WNetGetUniversalNameA`; `REPORT action=2 reason=0x00000005`; `REFUSE missing-export mpr.dll WNetGetUniversalNameA` |
| nsis-2 | copied | 120.2 | *.46-setup.exe None - 0 | 386 (5 / 379 / 2) | `[win32] load SHFOLDER missing-dll`; `[win32] library-miss SHFOLDER load`; `[win32] load USER32.dll missing-export:LoadImage` |
| wise-32 | ui | 120.2 | *.2.exe None - 1 | 3 (3 / 0 / 0) |  |
| wise-uplink | ui | 120.1 | *.exe None - 1 | 7 (6 / 0 / 0) |  |
| msi-20 | ui | 6.7 | *.exe 87 D 3 | 0 (0 / 0 / 0) |  |
| vb6-runtime | started | 2.5 | *.exe 0 - 0 | 6 (0 / 0 / 0) | `[win32] load kernel32.dll missing-export:IsTNT`; `[win32] load C:\WINDOWS\SYSTEM\COMCAT.DLL image-address-range`; `[win32] library-miss C:\WINDOWS\SYSTEM\COMCAT.DLL load` |
| dx81 | ui | 19.8 | *.exe 0 D 6 | 9 (9 / 0 / 0) |  |
| dx9c | ui | 120.1 | *.exe None D 9 | 0 (0 / 0 / 0) |  |
| is5-pe | ui | 120.2 | *.exe None D 12; Setup.exe None D 8; *._MP None - 0; _ISDEL.EXE None - 0 | 18 (18 / 0 / 0) |  |
| is-ar40 | ui | 7.5 | *.exe 0 D 10; is5boot.exe 0 - 0; *._MP 0 D 3 | 6 (4 / 0 / 0) |  |
| is-ar505 | ui | 120.2 | *.EXE None D 11; Setup.exe None D 8; *._MP None - 0; _ISDEL.EXE None - 0 | 132 (132 / 0 / 0) |  |
| is-ar30-32 | ui | 11.7 | *.EXE 0 D 11; is5boot.exe 1 D 3 | 0 (0 / 0 / 0) | `[win32] warning is5boot.exe is5-decode-2` |
| isx2 | ui | 120.1 | *.exe None D 9 | 0 (0 / 0 / 0) |  |
| iexpress-aoe | ui | 2.4 | *.exe 0 - 1 | 4 (4 / 0 / 0) |  |
| winzipse-ut | ui | 39.7 | *.EXE 0 D 5; Setup.exe 0 D 3 | 0 (0 / 0 / 0) | `[win32] load _System\Transient.dll missing-dll`; `[win32] library-miss _System\Transient.dll load`; `[win32] stub kernel32.dll GetProcessWorkingSetSize` |
| winzipse-rct | ui | 120.0 | *.EXE None D 6; Setup.exe None D 36 | 76 (76 / 0 / 0) |  |
| vendor-jazz2 | ui | 31.6 | *.exe 0 D 18 | 63 (0 / 0 / 5) |  |
| vendor-ta | ui | 14.7 | *.exe 13 D 9 | 3 (0 / 0 / 0) |  |
| vise-q3 | ui | 120.2 | *.exe None D 27 | 7 (7 / 0 / 0) |  |
| blizzard-diablo | ui | 120.2 | SETUP.EXE 0 - 0; *.exe None D 2 | 0 (0 / 0 / 0) |  |
| blizzard-sc | ui | 120.2 | SETUP.EXE 0 - 0; install.exe None - 1 | 0 (0 / 0 / 0) | `[win32] stub kernel32.dll SetVolumeLabelA` |
| is5-ne-worms | not-run (NE: Win16/DOS host, see closure) |  |  |  ( /  / ) |  |
| is3-16 | not-run (NE: Win16/DOS host, see closure) |  |  |  ( /  / ) |  |

Reading of the rows (first CiukiOS blocker per family):

- Inno Setup 4.2/5.2: the setup program (`is-*.tmp`) is refused at load, `REFUSE missing-export mpr.dll
  WNetGetUniversalNameA` (lane 1, fixed in Phase B).
- NSIS 2.46: installs 379 files and two shortcuts; `SHFOLDER` missing-dll on the way (lane 1).
- IExpress: the VB6 runtime package extracts and its INF step loads the bundled `COMCAT.DLL` from `C:\WINDOWS\SYSTEM`,
  refused by the loader with `image-address-range` (the DLL's fixed base lies in a range CiukiOS reserves; Windows 98
  loads it) — loader lane, added to fx-inst-engines; the MSI 2.0 redistributable ends with exit 87 after its first box
  (lane 3).
- WinZip SE + vendor setup (UT): `_System\Transient.dll` missing — the vendor setup looks for a file its own package
  should have extracted (to investigate in lane 2).
- InstallShield 32-bit self-extractor of an IS3-era package: `is5boot is5-decode-2` (the substitute bootstrap cannot
  decode that `_INST32I.EX_` variant; lane 4/6 with the Win16 path).
- InstallShield 5 PE stubs (Heroes III demo, Acrobat 5): self-extractor, `Setup.exe` and the engine `_INS*._MP` start;
  no engine dialog within 120 s (lane 4).
- Wise 32 (2): engine extracted, one window drawn once, no wizard within 120 s (lane 2).
- VISE (Quake III demo): 27 frames, 7 temp files at 120 s (known VISE completion issue, lane 2).
- Blizzard CD setups, DirectX 8.1/9.0c, InstallShield Express: UI reached; completion to be measured with scripted answers.

Static closure (`import_closure.py`, 607 PEs, 36,241 imports): 0 unresolved imports of a supported DLL among the
installer PEs that are visible before extraction (the Inno and NSIS blockers sit in compressed or dynamically loaded code,
which is why the dynamic census is the measure); missing DLLs: `MFC42.DLL` (Worms `WA.exe`; Windows 98 SE ships it in
`SYSTEM`), `MSVBVM50.DLL` (Worms `SoNow` help; Windows 98 ships it), `dxmfc.dll`, `ltkrn10n.dll`, `ltfil10n.dll` (Worms,
installed by its own setup), `glide2x.dll`/`metal.dll` (optional UT renderers).

## Decisions

- One lane per subsystem (plan): system surface first (fx-inst-sysfacts), then the 32-bit engines, MSI, IKernel, DirectX
  redistributables, Win16 families, shell/restart audit, acceptance.
- Phase B implements fx-inst-sysfacts without the Internet Explorer and Shockwave facts, which fx-wormsauto owns.
- `census.py` is the measuring tool for every lane; its records carry no installer text.
- Harness fix: the IS5 CD service (`test_is5boot.cd_services`) accepts the `desktop` keyword of `Services.start`, so an
  installer's own `CreateProcess` children (Inno's `.tmp`, IExpress' extracted setup) are served instead of failing the
  harness with a `TypeError`.

## H1 harness defects found by the census (fixed; harness only)

The first census runs showed nearly every GUI installer "hanging" with one window and no frame. The causes were in
the H1 test host, not in CiukiOS; each made every run of its kind unrepresentative, so they were fixed before measuring:

| Defect | Effect | Fix |
| --- | --- | --- |
| `h1_game.c` answered USER's accessibility publication (`DESK_ACCESS_PUBLISH`, window 0, since fx-gaps-a) with a `DESK_V3_RESULT`; USER refuses a window-0 RESULT for it (`apps/desktop/protocol.c`) and closes the desktop connection | `[win32] warning user32.dll desktop-connection-lost` in every GUI run: no window was ever shown | no reply, as `apps/desktop/client.c` |
| `host_services.py` treated `OPEN_ALWAYS` for reading as a write | self-extractors opening their own image on a read-only `D:` failed with 19 | the kernel's `open_always_read` rule (files.c, fx-installers) |
| H1 sections were read-only and capped at 16 MiB | PackageForTheWeb self-extractors map their package `PAGE_WRITECOPY` (98 MB for the Heroes III demo) | `PAGE_WRITECOPY` with `FILE_MAP_COPY` views, cap 256 MiB (the kernel's sections.c supports both) |
| `FILE_FLAG_DELETE_ON_CLOSE` refused with 120 | NSIS 2.x ended with exit 2 after its error box | delete when the last handle closes (kernel files.c `delete_on_close`) |
| `cd_services` `Services.start` lacked the `desktop` keyword | an installer's own `CreateProcess` child failed the harness with `TypeError` | keyword accepted |

## Phase B — fx-inst-sysfacts (implemented here)

1. **MPR.DLL surface.** All 88 named exports of the Windows 9x/NT MPR (Wine 10.0 `dlls/mpr/mpr.spec`); the build fails
   if one is missing (`scripts/win32/mpr.py WIN98_SE_EXPORTS`). `WNetGetUniversalNameA/W` (both info levels, short
   buffers, local drive 2250, no drive letter 1200), `WNetGetUserA/W`, `WNetGetProviderNameA/W`,
   `WNetGetNetworkInformationA/W`, `WNetUseConnectionA/W` (access name checked before connecting, as Wine),
   `WNetConnectionDialog1A/W`, `WNetDisconnectDialog1A/W`, `WNetClearConnections` are implemented over the existing
   router (`sdk/win32/mpr/surface.c`); the provider calls the single Windows Network provider lacks answer
   `ERROR_NOT_SUPPORTED` (50). Ordinal-only exports 1–25 are not provided (Windows-internal, no installer imports them).
   **GDI32 `LineDDA`.** With MPR complete, the next Inno Setup refusal was `missing-export gdi32.dll LineDDA` (Delphi's
   Graphics unit imports it); an offline import closure of the setup programs the census kept
   (`CIUKI_CENSUS_KEEP`, local only) shows no other unresolved import. Implemented after Wine 10.0
   `dlls/gdi32/objects.c` (`sdk/win32/gdi32/compat.c`), host test `engine_test.c line_dda`.
   **Loader: reserved preferred bases.** With MPR and `LineDDA` present Inno Setup reached its first box and then
   failed to load its own `_shfoldr.dll`, refused like the VB6 runtime's `COMCAT.DLL` with `image-address-range`:
   `sdk/win32/ldr/loader.c` refused any application image preferring a base at or above 0x70000000 (the builtin
   region) even when it carries relocations. Windows relocates a DLL whose preferred base is unavailable (Microsoft
   PE/COFF specification, base relocations); the kernel's `w32_loader_image` already retries a relocatable image at
   another base. The loader now hands such an image to the kernel without a base (record
   `[win32] load <dll> relocated-from-reserved-base`); an image without relocations keeps the refusal. Test
   `tests/host/win32/test_loader.py test_fx_inst_sysfacts_reserved_preferred_base_is_relocated` (fails on the old
   loader with `REFUSE image-address-range 193`).
2. **SHFOLDER.DLL.** A builtin forwarding `SHGetFolderPathA/W` to the qualified SHELL32 (`scripts/win32/shfolder.py`).
3. **Version resources.** `scripts/win32/win98_versions.py` is the one table: Windows 98 SE 4.10.2222 for the core
   DLLs, ADVAPI32 4.80.0.1675, the multimedia DLLs 4.03.1998, DirectX 7.0a 4.07.00.0716 for DDRAW/DSOUND/DINPUT/
   DINPUT8/DSETUP, HTML Help 4.74.8702, IE 5.0 build 2614.3500 for ADVPACK and SHFOLDER. Every builder writes its
   resource through `win98_versions.apply()`; the staged Wine PEs without a resource (ADVPACK) get the table value
   (`upper_dlls.stage_reused`), Wine PEs with their own resource keep it (COMCTL32 5.81, SHELL32 6.0). The product
   identity strings stay CiukiOS (no Microsoft company name). SETUPAPI, COMBASE, WAB32, CIUKISHELL and the absent-DLL
   stubs keep 0.0.0.0 (no verified Windows 98 SE value / not Windows 98 files).
4. **`version.dll` paths.** The builtin's version answers only for a bare name or a system directory
   (`C:\WINDOWS\SYSTEM`, `SYSTEM32`, `C:\System\Win32`, `C:\CiukiOS\System\Win32`); any other path reads the file, so
   a setup's bundled `COMCTL32.DLL` reports its own version.
5. **Registry facts.** `apps/w32srv/defaults.c` `facts_install` (component `Software\CiukiOS\Components\Win98Facts`,
   version 1): the Windows 98 SE `CurrentVersion` values, `DevicePath`, the Windows 9x `RunServices`/`RunServicesOnce`
   keys, `SharedDLLs`/`App Paths`/`Uninstall` containers and the DirectX `Version` reach existing hives once; values a
   hive already has are kept.

Not changed here (fx-wormsauto): `Software\Microsoft\Internet Explorer`, the versions of `shdocvw.dll`, `urlmon.dll`,
`wininet.dll`, the Shockwave/Macromedia keys. Windows 98 SE reference for that lane: IE `Version` `5.00.2614.3500`.

## After Phase B (H1)

Inno Setup 4.2.7 and 5.2.3 load their setup program and run the wizard; there is no refusal, and Inno's
`_shfoldr.dll` is relocated. NSIS 2.46 loads SHFOLDER and installs 379 files and 2 shortcuts. The VB6 runtime loads
its `COMCAT.DLL` (relocated) and then ends with exit 43, which is lane 2's next item. Every other family is unchanged
from the table above. The full tables before and after are in `build/codex/fx-instcensus-report.md`, and the real-installer
regression tests are in `tests/host/win32/installers/test_census_media.py`.

## Round 2 (fx-inst-sysfacts-r2, 2026-11-18)

The unresolved Windows 98 SE imports listed above are implemented, following Wine 10.0 (the directive's reference) and
the Microsoft documentation of each call. Sources: Wine 10.0 `dlls/win32u/dc.c` (`set_graphics_mode`,
`NtGdiGetTransform`, `DC_UpdateXforms`), `dlls/win32u/mapping.c` (`NtGdiModifyWorldTransform`, `combine_transform`),
`dlls/gdi32/enhmetafile.c` (`GetEnhMetaFileW`), `dlls/gdi32/icm.c` (`GetICMProfileA/W`),
`dlls/kernelbase/string.c` (`CharNextExA`, `CharPrevExA`), `dlls/user32/uitools.c` (`DrawAnimatedRects`),
`dlls/winspool.drv/info.c` (`DeletePrinter`, `DeletePrinterDriverExW`, `DeletePortW`, `DeleteMonitorW`,
`GetPrinterDriverDirectoryW`).

| Export | Behaviour | Code | Test |
| --- | --- | --- | --- |
| GDI32 `GetGraphicsMode`, `SetGraphicsMode` | GM_COMPATIBLE (1) default, GM_ADVANCED (2); other values fail; returns the previous mode; going back to GM_COMPATIBLE keeps the world transform (Wine comment, same as Windows) | `sdk/win32/gdi32/objects.c` | `engine_test.c` `world_and_profiles` |
| GDI32 `GetWorldTransform`, `SetWorldTransform`, `ModifyWorldTransform` | XFORM kept as the caller's IEEE single bits and as 16.16 fixed point (GDI32 has no FPU); SetWorldTransform needs GM_ADVANCED and a non-zero determinant; MWT_IDENTITY, LEFTMULTIPLY (xform x world), RIGHTMULTIPLY (world x xform); the transform applies in `gdi_transform` (every drawing call) and `LPtoDP`/`DPtoLP` | same | same |
| GDI32 `GetEnhMetaFileA/W` | opens the file read-only, requires an EMR_HEADER with the ` EMF` signature, copies it into a metafile object; anything else fails | `sdk/win32/gdi32/metafile.c` | same (round trip byte for byte, non-EMF and missing file fail) |
| GDI32 `GetICMProfileA/W` | the sRGB profile in `C:\WINDOWS\SYSTEM\COLOR`; Wine's buffer rules (no buffer: size and FALSE; short: size, ERROR_INSUFFICIENT_BUFFER) | `sdk/win32/gdi32/upper.c` | same |
| USER32 `CharNextExA`, `CharPrevExA` | lead byte of the code page plus a trail byte is one character; NUL is not stepped over (kernel32 `IsDBCSLeadByteEx`) | `sdk/win32/user32/text.c`, `scripts/win32/user32.py` | `user32_test.c` `win98_text_surface` |
| USER32 `DrawAnimatedRects` | draws nothing and succeeds (Wine does the same; the desktop animates its own windows) | `sdk/win32/user32/classic.c` | same |
| WINSPOOL `GetPrinterDriverDirectoryA/W` | `C:\WINDOWS\SYSTEM`, level 1 only (124), sizes in bytes, 122 for a short buffer, 1805 for another environment | `sdk/win32/gdi32/printing.c`, `sdk/win32/include/w32/printing.h` | `printing_test.c` |
| WINSPOOL `DeletePrinter` | removes the printer the handle names, passes the default to the first remaining one | same | same |
| WINSPOOL `DeletePrinterDriverA/W`, `DeletePortA/W`, `DeleteMonitorA/W` | the native driver, ports and monitor are system components: 3001 while in use, 5 for the native port/monitor, 1797/1796/3000 for unknown names, 1801 for a remote server | same | same |

WINSPOOL.DRV forwarders come from the names in `printing.h`, so the header is the export list.

**Decision recorded.** Windows 98 itself fails `SetGraphicsMode(GM_ADVANCED)` and the world-transform calls (the
2026-11-18 status above says so); the directive says to follow Wine 10.0, which supports them. They are implemented as
Wine does. Programs that probe the mode and fall back on failure then take the NT path.

**Uninstaller fixture.** `test_original_uninstaller_copies_launches_and_exits` expected the older
duplicates-dropped `WritePrivateProfileString` rule; since `fx-installers` (2026-11-16, `docs/validation/fx-installers.md`,
Wine `profile.c`) only the first matching key is rewritten, so the `NUL=<directory>` line stays in WININIT.INI. The
fixture's exact-bytes expectation (`flow_driver.py`) now describes that rule; the failure was the stale expectation,
not the product code.
