# fx-instcensus — installer families of 1996–2004 games: census, Windows 98 SE probes, CiukiOS measurement

Directive: `docs/directives/fx-instcensus.md` (in git history) (owner, 2026-11-18). Host evidence only (the H1 adapter); QEMU and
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

## Acceptance lane (fx-inst-acceptance, 2026-11-18)

Directive `docs/directives/fx-inst-acceptance.md` (lane 8). Host evidence only; the `acc-installers` run on `qemu-t23`
stays with the lead. This record concerns Windows 95/98 Win32 installers and their 16-bit stubs; Windows NT's NTVDM is not
involved anywhere.

### What the lane adds

| Piece | File | Role |
| --- | --- | --- |
| Stage record | `tests/host/win32/installers/census_stages.json` | per census family: floor (the stage it must reach at least), last measurement, the lanes that advance it, gate (`completed` for every family: upd12 ships only with all of them), the QEMU case |
| Forward-only rules and table | `tests/host/win32/installers/census_stages.py` | `check` (floors never drop against the previous record, measurements never below a floor), `merge` (a better measurement raises the floor, a worse one is an error), `render`/`--write` (the table below) |
| Local-only census test | `tests/host/win32/installers/test_census_media.py` `CensusStageTests` | one test per family, run through `census.run_one(until=<floor>)`; skipped when `legacy/local/installers/<id>` (or the workload / owner medium) is absent; fails below the floor |
| Stage markers instead of time limits | `tests/host/win32/installers/census.py` `wait_for`/`live_stage`; `test_census_wait.py` | the wait ends on the floor's marker, on the exit of every process, on a stall (no new record line, file, process or CPU second for the family's seconds, at least 60 s) or on a cap of six times those seconds; a loaded host only lengthens a run (see "Round 2") |
| Host twins of the authored families | `tests/host/win32/installers/test_installer_media.py`, `test_shellreboot.py` | NSIS 2.51 and 3.11, CAB self-extractor, advpack INF chain, the authored MSI, `compat.exe relative/shellexec`, the Win16 `WinExec` and the shell probe's restart children and Program Manager conversation run on H1 (or the hosted Win16 harness) from exactly the files of the QEMU installer CD / image |
| Authored installer CD | `scripts/test/iso_fixtures.py` `content: "installers"`; `scripts/win32/{msi,nsis3,compat}_fixture.py` | `NSIS2\SETUP.EXE`, `NSIS3\SETUP.EXE`, `CABSFX\SETUP.EXE`+`FIXTURE.CAB`, `INFCHAIN\SETUP.EXE`+`FIXTURE.CAB`+`CHAIN.INF`, `MSI\MSIDRIVE.EXE`+`MSI\SRC\*`, `COMPAT\COMPAT.EXE`+children+`EXIT3.EXE`+`SETUPB.BAT`, `WIN16\WINEXEC.EXE`+`CHILD16.EXE`; reproducible, no commercial bytes |
| Image-resident probe | `scripts/win32/shellaudit_fixture.py`; `scripts/win32/builtins.py` | `shellaudit.exe` (`tests/win32/fixtures/installers/shellaudit.c`) built beside the other fixtures and listed in `fixtures.json`, so the image has `C:\System\Win32\Fixtures\shellaudit.exe` for `acc-installer-restart` and `acc-installer-progman` |
| Local-only CD | `iso_fixtures.py` `content: "local"` + `source` | a directory below `legacy/local` or `build/downloads/win32` mastered as a Joliet CD in the run directory (long names kept, `*.receipt.json` left out); nothing enters the repository, the image or a release |
| Suite | `tests/suites/acc-installers.json`, generated by `scripts/test/installer_cases.py` | 36 acceptance cases: 11 authored (NSIS 2.51, NSIS 3.11, CAB SFX, INF chain, MSI, restart, Program Manager, relative-child, shellexec-dir, Win16 WinExec, DOS from Win32), 25 local-only (one per census family); run by `scripts/test/acceptance.sh --suite acc-installers [--case acc-installer-<family>]` |
| `installed` disk check | `scripts/test/acceptance.py` | the census `copied` stage on QEMU: at least `min_files` files added outside TEMP and WINDOWS (overlay delta after shutdown) |
| `registry_present` disk probe | `acceptance.py`, `win32_inventory.py` | the positive twin of `registry_absent`: every expression must match at least one committed hive key (the Uninstall key survived) |
| Summary line | `acceptance.py` `installer_stage`/`describe` | `installer stage: <highest of started, ui, copied, completed that passed>` under every installer case of `summary.txt` |
| `msidrive all` | `tests/host/win32/msi/msidrive.c` | one process that stages `MSI\SRC` from the CD into `C:\MSITEST\SRC`, authors the package with MSI.DLL, installs it with `MSIEXEC.EXE /i /qn`, removes it with the Add/Remove command; `C:\MSITEST\all.txt` is the evidence (29 `OK` lines and `DONE 0`) |

Stages are the census stages: `started` (the installer's process ran), `ui` (a window of it was shown), `copied` (files were
installed outside TEMP and WINDOWS), `completed` (exit 0 after installing). On QEMU they are the checks `started`
(`[win32] start pid=`), `ui` (`[desktop] window pid=... state=shown`), `copied` (overlay delta) and `completed`
(`[win32] exit pid=... code=00000000`); a case also asserts no `[win32] refuse missing-dll|missing-export|invalid-image`
record from the installer's start on (required once the family reaches `ui`).

### How a lane advances a family

A lane that makes a family reach a higher stage runs `CIUKI_CENSUS_JSONL=<file> python3 -B -m unittest
tests.host.win32.installers.test_census_media.CensusStageTests.test_<id>` and then
`python3 -B -m tests.host.win32.installers.census_stages --merge <file> --base=<commit> --write`, which raises the floor,
rewrites this table and the JSON; `python3 -B scripts/test/installer_cases.py --write` re-emits the suite (the steps of the
stages up to the floor become required, the ones above carry `known_failure` naming the first lane of `advances`). Lowering
a floor is refused by the tests (`census_stages.check` against HEAD).

### Per-family stage table (generated from `census_stages.json`; do not edit by hand)

`floor` is what the host test enforces, `measured` the last census run (seconds of the run, `base` commit in the JSON). The
authored rows have no census measurement: their evidence is the host twin and the QEMU case.

<!-- census-stages:begin -->
| id | family | floor | measured | gate | advanced by | acceptance case |
| --- | --- | --- | --- | --- | --- | --- |
| inno-2 | Inno Setup 2.0 | completed | completed (49.0 s) | completed | fx-inst-engines | `acc-installer-inno2` |
| inno-3 | Inno Setup 3.0 | completed | completed (61.0 s) | completed | fx-inst-engines | `acc-installer-inno3` |
| inno-4 | Inno Setup 4.2 | completed | completed | completed | fx-inst-engines, fx-inst-shellreboot | `acc-installer-inno4` |
| inno-5 | Inno Setup 5.2 | completed | completed | completed | fx-inst-engines, fx-inst-shellreboot | `acc-installer-inno5` |
| nsis-2 | NSIS 2.46 | completed | completed (315.3 s) | completed | fx-inst-engines, fx-inst-shellreboot | `acc-installer-nsis2` |
| wise-32 | Wise Installation System 32-bit | completed | completed (96.1 s) | completed | fx-inst-engines | `acc-installer-wise32` |
| wise-uplink | Wise Installation System 32-bit (game) | ui | ui (300.1 s) | completed | fx-inst-engines | `acc-installer-wise-uplink` |
| msi-20 | Windows Installer 2.0 redistributable (IExpress + MSI) | completed | completed (14.5 s) | completed | fx-inst-engines | `acc-installer-msi20` |
| msi-python24 | Windows Installer package (Python 2.4, 2004) | ui | ui (29.8 s) | completed | fx-inst-ikernel | `acc-installer-msi-python24` |
| vb6-runtime | IExpress (VB6 SP6 runtime, advpack INF) | completed | completed (15.1 s) | completed | fx-inst-engines | `acc-installer-vb6-runtime` |
| dx81 | DirectX 8.1 redistributable (WinZip SE + DXSETUP) | ui | ui (22.3 s) | completed | fx-inst-dxredist | `acc-installer-dx81` |
| dx9c | DirectX 9.0c redistributable (IExpress + DXSETUP) | ui | ui (300.1 s) | completed | fx-inst-dxredist | `acc-installer-dx9c` |
| is5-pe | InstallShield 5.x PE stub (game demo) | ui | ui (300.0 s) | completed | fx-inst-ikernel | `acc-installer-is5` |
| is-ar40 | InstallShield 5.x self-extracting (Acrobat Reader 4) | ui | ui (7.3 s) | completed | fx-inst-ikernel | `acc-installer-is-ar40` |
| is-ar505 | InstallShield 5.5/6 self-extracting (Acrobat Reader 5) | ui | ui (300.0 s) | completed | fx-inst-ikernel | `acc-installer-is6` |
| is-ar30-32 | InstallShield 3 32-bit self-extracting (Acrobat Reader 3) | ui | ui (11.1 s) | completed | fx-inst-win16, fx-inst-ikernel | `acc-installer-is3-32` |
| isx2 | InstallShield Express 2 product setup | ui | ui (240.1 s) | completed | fx-inst-ikernel | `acc-installer-isx2` |
| is6-mdk2 | InstallShield 6 IKernel (game demo) | ui | - | completed | fx-inst-ikernel | `acc-installer-is6-mdk2` |
| iexpress-aoe | IExpress + Microsoft game setup (setupenu.dll) | ui | ui (2.3 s) | completed | fx-inst-engines | `acc-installer-iexpress-aoe` |
| winzipse-ut | WinZip SE + vendor Setup.exe | ui | ui (31.4 s) | completed | fx-inst-engines | `acc-installer-winzipse-ut` |
| winzipse-rct | WinZip SE + vendor Setup.exe | ui | ui (300.2 s) | completed | fx-inst-engines | `acc-installer-winzipse-rct` |
| vendor-jazz2 | Vendor installer (Jazz Jackrabbit 2) | completed | completed (31.2 s) | completed | - | `acc-installer-vendor-jazz2` |
| vendor-ta | Vendor installer (Total Annihilation) | copied | copied (14.4 s) | completed | fx-inst-engines | `acc-installer-vendor-ta` |
| vise-q3 | MindVision VISE | ui | ui (300.2 s) | completed | fx-inst-engines | `acc-installer-vise-q3` |
| blizzard-diablo | Blizzard CD setup | ui | ui (240.2 s) | completed | fx-inst-engines | `acc-installer-blizzard-diablo` |
| blizzard-sc | Blizzard CD setup | ui | ui (240.0 s) | completed | fx-inst-engines | `acc-installer-blizzard-sc` |
| setupfactory-5 | Setup Factory 5 (irsetup) | completed | - | completed | fx-inst-engines | `acc-installer-setupfactory-5` |
| setupfactory-6 | Setup Factory 6 (irsetup) | ui | - | completed | fx-inst-engines | `acc-installer-setupfactory-6` |
| ghost-studio | Ghost Installer Studio demo setup | completed | completed | completed | fx-inst-engines | `acc-installer-ghost-studio` |
| gentee | Gentee installer | completed | - | completed | fx-inst-engines | `acc-installer-gentee` |
| is5-ne-worms | InstallShield 5 NE stub (Worms CD, fx-wormsauto) | not-run | not-run | completed | fx-inst-win16, fx-wormsauto | `acc-installer-is5-worms` |
| is3-16 | InstallShield 3 16-bit self-extracting | not-run | not-run | completed | fx-inst-win16 | `acc-installer-is3` |
| nsis-20 | NSIS 2.0 | completed | completed (63.0 s) | completed | fx-inst-engines | `acc-installer-nsis20` |
| nsis-3 | NSIS 3.08 | completed | completed | completed | fx-inst-engines | `acc-installer-nsis3` |
| nsis2-authored (authored) | NSIS 2.51 (config/nsis.json) compiling tests/win32/fixtures/nsis/fixture.nsi | completed | host twin | completed | - | `acc-installer-nsis2-authored` |
| cab-sfx (authored) | CAB self-extractor (IExpress/WinZip SE pattern, authored stub over an MSZIP cabinet) | completed | host twin | completed | - | `acc-installer-cab-sfx` |
| iexpress-inf (authored) | IExpress advpack INF chain (authored stub, setupapi/advpack over a cabinet) | completed | host twin | completed | - | `acc-installer-iexpress` |
| msi (authored) | Windows Installer package authored and installed by the test (MSI.DLL table writer, MSIEXEC.EXE) | completed | host twin | completed | - | `acc-installer-msi` |
| nsis3-authored (authored) | NSIS 3.11 ANSI (config/nsis3.json, built with the pinned SCons 4.10.1) compiling tests/win32/fixtures/nsis3/fixture.nsi | completed | host twin | completed | - | `acc-installer-nsis3-authored` |
| restart (authored) | Restart processing: WININIT.INI [rename], RunOnce and RunOnceEx run after a real restart (authored probe shellaudit.exe, fx-inst-shellreboot) | completed | host twin (+ QEMU: the physical Restart from Start > Shut Down and the desktop boot-time pass (H1 drives the virtual restart sequence)) | completed | - | `acc-installer-restart` |
| progman (authored) | Program Manager DDE group and item (authored probe shellaudit.exe progman, DDEML client, fx-inst-shellreboot) | completed | host twin | completed | - | `acc-installer-progman` |
| relative-child (authored) | Bare-name child lookup and lpCurrentDirectory (authored compat.exe relative, fx-installcompat) | completed | host twin | completed | - | `acc-installer-relative-child` |
| shellexec-dir (authored) | ShellExecute lpDirectory and WinExec of a GUI child that WinExec waits for until its first GetMessage (authored compat.exe shellexec strict, fx-installcompat, fx-inst-acceptance) | completed | host twin (+ QEMU: the WinExec wait itself (H1 has one GUI queue and answers the cross-process input-idle query with an error: the kernel rule is kernel_core_test and user32_test test_input_idle)) | completed | - | `acc-installer-shellexec-dir` |
| win16-winexec-pe (authored) | Win16 setup that WinExecs a PE (authored winexec16.exe, Open Watcom 1.9, fx-installcompat) | completed | host twin (+ QEMU: the child process itself (the hosted Win16 harness records the launch, it does not run the PE)) | completed | - | `acc-installer-win16-winexec-pe` |
| dos-from-win32 (authored) | DOS programs started from Win32: EXE exit code, BAT, command.com /c (authored compat.exe dos, fx-dosfromwin) | completed | QEMU only | completed | - | `acc-installer-dos-from-win32` |
| dos-pipe (authored) | DOS program with redirected standard handles from Win32 (authored compat.exe dospipe, PIPE.EXE, fx-dosfromwin part 6 (d)) | completed | QEMU only | completed | - | `acc-installer-dos-pipe` |
| win16-winexec-bat (authored) | Win16 setup that WinExecs a DOS batch (authored winexec16.exe bat, SETUPW.BAT, Open Watcom 1.9, fx-dosfromwin part 6 (e)) | completed | host twin (+ QEMU: the DOS Box and the batch itself (the hosted Win16 harness records the launch of the quoted full path and exits 0 without waiting)) | completed | - | `acc-installer-win16-winexec-bat` |
| wizard-thread (authored) | Wizard worker thread: cross-thread SendMessage ends the wizard (authored dlgthread.exe, fx-gap61 G7) | completed | host twin | completed | - | `acc-installer-wizard-thread` |
<!-- census-stages:end -->

### Measured at the base of this lane (H1, 2026-11-18, commit 740e66d3a, lanes 1 and 5 merged)

The table above is the full census run of that commit (`CIUKI_CENSUS_JSONL`/`--merge`, 25 families, about 1 h 40 min under
`nice -n 19`). Against the table of "After Phase B": Inno Setup 4.2/5.2 reach `ui` (wizard shown, no refusal), NSIS 2.46
`copied`, Jazz Jackrabbit 2 `completed`, Total Annihilation `copied` (exit 13 earlier), the VB6 runtime stays `started`
(its `COMCAT.DLL` now loads, the INF step ends elsewhere: lane 2), `msi-20` stays at its first box (`instmsia.exe`, lane 2),
`msi-python24` was downloaded in round 2 (see below) and reaches `ui` (`msiexec /i` shows its dialog, 4 GDI frames, no file
written outside the system folder, exit code 67 after the box closes: the first blocker for the Windows Installer lane), and the two NE entries are not run by the PE census
(the Win16 lane moves them). Families that other lanes will advance are marked in the `advanced by` column
(`fx-inst-engines`, `fx-inst-ikernel`, `fx-inst-win16`, `fx-inst-dxredist`, `fx-inst-shellreboot`, `fx-wormsauto`).

### Sources

- QEMU Machine Protocol, `blockdev-change-medium` (the QMP call the runner uses to insert the generated CD):
  <https://www.qemu.org/docs/master/interop/qemu-qmp-ref.html>.
- ECMA-119 / ISO 9660 levels and the Joliet extension: a level 3 image without Joliet renames `nsis-2.46-setup.exe` to
  `NSIS_2_46_SETUP.EXE` (observed with the runner's xorriso), which breaks installers that find their data by name; the
  local-only media are therefore Joliet images (`joliet: true`), as the real installer CDs of the period are.
- Windows 98 Resource Kit, chapter 31 troubleshooting (`build/rskt/wrkc31_10.htm`): the Add/Remove Programs Install/Uninstall list
  is the `HKEY_LOCAL_MACHINE\Software\Microsoft\Windows\CurrentVersion\Uninstall` key — the registration the NSIS and MSI
  authored cases leave and the MSI case proves removed.
- NSIS `/S` silent mode (case sensitive): <https://nsis.sourceforge.io/Docs/Chapter3.html>,
  <https://nsis.sourceforge.io/Which_command_line_parameters_can_be_used_to_configure_installers>.
- `msiexec /i`, `/x`, `/qn`, `/l*v` (the log directory must exist: `C:\MSITEST`):
  <https://learn.microsoft.com/windows-server/administration/windows-commands/msiexec>,
  <https://learn.microsoft.com/en-us/windows/win32/msi/command-line-options>.

### Decisions

1. **A separate acceptance suite, not `f5-installers.json`.** The directive names `f5-installers.json`; its ten cases are
   `win32-installer` tier cases that select kernel probes and have no `acceptance` flag, and `run.py --case` and the summary
   (`write_summary`, `verdict`) only serve suites with `acceptance: true`. The cases are in `tests/suites/acc-installers.json`
   (run `scripts/test/acceptance.sh --suite acc-installers`, the name the directive's acceptance clause uses). The ten
   `f5-installers.json` cases stay as they are. If the lead prefers the single file, the generator can emit into it once the
   tier runner accepts `acceptance` cases beside probe cases.
2. **Local-only cases are `pending` declarations that require the media.** A machine without the media records `not_run` with a
   `required pending` reason (the verdict is INCOMPLETE, never ACCEPTED), the lead's machine runs them. The media are mastered at run
   time from `legacy/local/...` or `build/downloads/win32/...` into the run directory and deleted with it.
3. **NSIS 3 is authored, Inno Setup is covered by the real installers (round 2, lead decision).** NSIS 3.11 and SCons 4.10.1 are
   pinned (`config/nsis3.json`, see "Round 2"); the authored NSIS 3 case is `acc-installer-nsis3-authored`. Inno Setup's compiler
   (ISCC) is a Delphi program for Windows and no free source build exists: the lead decided that the real Inno Setup 4.2 and 5.2
   installers and NSIS 2.46 (the local-only cases `acc-installer-inno4`, `-inno5`, `-nsis2`) carry those families; there is no
   `acc-installer-inno-authored` case.
3b. **The authored NSIS cases run silently (`/S`)** (lead decision, round 2). In H1 the wizard path of the authored NSIS 2.51 fixture does not advance
   past its first page (the harness `defaults` key reaches the components page only); the flow tests of the fixture are all `/S`.
   The wizard path of NSIS is covered by the local-only NSIS 2.46 case.
4. **Floors are the measurements at the base commit** and only move forward; the QEMU cases use the same floors (a family that
   reaches less on QEMU than on H1 fails its case, which is information for the lead). Steps above the floor are recorded with
   `known_failure` naming the first lane of `advances`.
5. **The QEMU patterns for the local-only cases are not calibrated.** They follow `acc-installshield5` and
   `acc-uninstall-win32` (window, focus and exit records; Enter on every application window that holds the focus, Files windows
   closed); the first QEMU run of each family calibrates the wizard and the timeouts.

## Round 2 (2026-11-18, lead decisions applied)

### Decisions of the lead

1. The suite stays in `tests/suites/acc-installers.json` (`acceptance: true`).
2. The real Inno 4.2/5.2 and NSIS 2.46 cases carry those families; SCons and the NSIS 3 source are pinned to author an NSIS 3
   fixture. 3. The authored NSIS cases run `/S`. 4. The Python 2.4 MSI is downloaded into `legacy/local/installers/msi-python24`
   (local only) and its floor measured.

### NSIS 3 and SCons pins

Upstream release files, kept in `build/downloads/nsis3/` (untrusted data, never run except by the pinned build):

| File | Source | sha256 |
| --- | --- | --- |
| `nsis-3.11-src.tar.bz2` | <https://downloads.sourceforge.net/project/nsis/NSIS%203/3.11/nsis-3.11-src.tar.bz2> | `19e72062676ebdc67c11dc032ba80b979cdbffd3886c60b04bb442cdd401ff4b` |
| `nsis-3.11.zip` (Windows stubs, includes, plugins) | <https://downloads.sourceforge.net/project/nsis/NSIS%203/3.11/nsis-3.11.zip> | `c7d27f780ddb6cffb4730138cd1591e841f4b7edb155856901cdf5f214394fa1` |
| `scons-4.10.1.tar.gz` | <https://pypi.org/project/SCons/4.10.1/> (the file URL is in `config/nsis3.json`) | `99c0e94a42a2c1182fa6859b0be697953db07ba936ecc9817ae0d218ced20b15` (equal to the digest PyPI's JSON API publishes) |

SourceForge publishes no SHA-256 for the NSIS files: the pin is the hash of the files fetched on 2026-11-18, recorded with their
sizes in `config/nsis3.json`; the build refuses any other bytes and never downloads. `scripts/build_nsis3.py` extracts SCons and
the NSIS source into new directories under `build/tools/nsis3`, runs the SCons of the archive with `python -I`
(`scons SKIPSTUBS=all SKIPPLUGINS=all SKIPUTILS=all SKIPMISC=all SKIPDOC=all NSIS_CONFIG_CONST_DATA_PATH=no VERSION=3.11 makensis`,
the options of the NSIS `INSTALL` file), takes the stubs and plugins from the release ZIP (`NSISDIR`), checks
`makensis -VERSION` = `v3.11` and records the inputs, the compiler and the hash of every release file in `build.json` (about
15 s, g++ and zlib only). `scripts/win32/nsis3_fixture.py` compiles `tests/win32/fixtures/nsis3/fixture.nsi` twice (the two
installers must be byte-identical: 40254 bytes, sha256 `67d6e0d0...68cf`). The script is an ANSI installer: NSIS 3's default
Unicode installers use the wide API, which Windows 95/98 do not have (NSIS documentation, "Unicode installer"). The host twin
`AuthoredMediaTests.test_nsis3` runs it silently on H1 in 11 s (files, `Readme.lnk`, Uninstall key); the QEMU case is
`acc-installer-nsis3-authored`.

### Python 2.4 MSI

`python-2.4.msi` (10887168 bytes, sha256 `f267d4a9e17df0d5c3ee3920ccc78cc8926b8c8cd7815071da468621762d5534`) from
<https://www.python.org/ftp/python/2.4/python-2.4.msi> into `legacy/local/installers/msi-python24/` (untracked). Census on H1:
stage `ui` in 29.8 s (`msiexec.exe /i`, exit 67 after the dialog, 4 frames, 742 record lines); the floor is `ui`, the first
blocker is the Windows Installer lane's.

### Stage markers instead of time-limited counts

Round 1 measured a stage after a fixed number of seconds per family (240–300 s): a loaded host could fall below a floor it
reached on a quiet one (`nsis-2` was measured at `copied` exactly at its 240 s limit). `census.wait_for` now reads the markers
of the run while it is in flight (`live_stage`: a dialog or GDI frame = `ui`; a file outside TEMP and WINDOWS = `copied`; the
first process exited 0 with every process gone = `completed`) and ends on the first of

- the floor's marker (`CensusStageTests` passes `until=<floor>`; `completed` needs the exit of every process),
- the exit of every process,
- a stall: no new record line, installed file, process or whole CPU second of the host processes for the family's seconds
  (at least 60 s) — CPU time and records advance with the installer, not with the wall clock,
- a cap of six times those seconds (30 min at most).

`--seconds=N` keeps the old fixed deadline for local diagnosis. Measured with the new wait: `inno-4` reaches `ui` in 6 s,
`nsis-2` `copied` in 21 s (both formerly run to 240 s), so the floor tests are also faster. A full census (no `until`) now
ends on stall or cap, not on the limit; `test_census_wait.py` drives the wait with a fake clock (a marker 700 s into a 240 s
family still counts; a stalled run stops; progress postpones the stall but not the cap).

### Probes of the image: restart, Program Manager and the installcompat cases

- `shellaudit.exe` (lane 7's authored probe) is now built by `scripts/win32/builtins.py` through `shellaudit_fixture.py` and listed
  in `fixtures.json`: the image has `C:\System\Win32\Fixtures\shellaudit.exe` (the lead builds the image; nothing was built here).
  It copies the authored `child.exe` beside it to the RunOnce/RunOnceEx targets `ONCE.EXE`/`EX.EXE` and, with the argument
  `progman`, holds an installer's DDEML conversation with Program Manager (`CreateGroup`, `AddItem`, `Groups`).
- `acc-installer-restart`: boot, Win+R `shellaudit.exe`, exit 0, Start > Shut Down > Restart, second boot, then the records
  `[win32] restart begin flags=2`, the starts of `ONCE.EXE` then `EX.EXE` and `[win32] restart complete handed=3` (RunOnce `Cleanup`, RunOnceEx `Line1` and the `dll|function` `Line2`, which starts no process); overlay: `FINAL.DAT`
  (moved over by `WININIT.INI`), `WININIT.BAK`, `child.done`; absent `WININIT.INI`, `OLD.TMP`, `NEW.TMP`; the Uninstall and SharedDLLs
  keys present (`registry_present`); the Windows 98 SE facts of `SHELLAUD.LOG` checked as the absence of any other value.
  Windows behaviour: `WININIT.INI` is processed at the restart and retired as `WININIT.BAK`, RunOnce before RunOnceEx
  (Microsoft KB Q140570, KB 179365, KB 232509; see `fx-inst-shellreboot.md`).
- `acc-installer-progman`: `shellaudit.exe progman`, the `[win32] progman op=CreateGroup/AddItem` records, the Start menu folder
  `Ciuki Audit` with `Audit Item.lnk` (target `ONCE.EXE`) and the Uninstall key (Platform SDK "Command-String Interface"; KB Q138800;
  Resource Kit chapter 25: groups are Start menu folders).
- `acc-installer-relative-child`, `-shellexec-dir`, `-dos-from-win32` run `D:\COMPAT\COMPAT.EXE <mode>` (`tests/win32/fixtures/installers/compat.c`,
  children `compatchild.c`), and `acc-installer-win16-winexec-pe` `D:\WIN16\WINEXEC.EXE` (`tests/host/win16/apps/winexec16.c`, Open
  Watcom 1.9); the proposals of `fx-installcompat.md` and `fx-dosfromwin.md` section 6. `COMPAT.LOG` holds one `OK <check>` line per check and
  `DONE 0` (a `FAIL` line names what the child saw). Sources: Microsoft Learn CreateProcess (search order: the application's directory,
  the current directory, system directories; `.exe` appended), ShellExecute `lpDirectory`, WinExec ("returns when the started process
  calls GetMessage or a time-out"), and Wine 10.0 `dlls/kernel32/process.c` (WinExec waits for input idle only when user32 is loaded,
  hence `compat.exe` imports user32). Host twins: `test_compat_relative`, `test_compat_shellexec`, `Win16WinExecTests` (the hosted
  Win16 harness records the PE launch); the DOS checks cannot run on H1 (no desktop DOS Box; the test only proves the report names the
  three checks). The DOS `.EXE` is a 517-byte MZ file (512-byte header, `MOV AX,4C03h / INT 21h`).
  - H1 measure: all three relative checks and `shellexec-dir` pass on the production DLLs; `WinExec` returned before the child
    wrote its file on H1 (round 2: a child without a message queue answered `WaitForInputIdle` at once, fx-installcompat). Round 3
    changed that rule in the kernel (section "Round 3" below); H1 still cannot model the cross-process query, so the twin keeps
    recording `winexec-waited-for-input-idle=0|1` in `COMPAT.INFO` and only the QEMU case (`shellexec strict`) judges it.
  - A Win16 task has no `lpCurrentDirectory` and the hosted harness has no INT 21h/3Bh, so the Win16 setup WinExecs by full path and
    does not start a DOS batch (that stays `host_execution_test.c`).

### Guest values the lead must calibrate on the first QEMU run

Every regex and timeout below is a design guess without a QEMU run behind it; the first `acc-installers` run settles them.

| Where | Value | Why it is uncalibrated |
| --- | --- | --- |
| all CD cases | `media-mount` `drive=(?P<cd>D)`, 240 s; `media-autoplay` optional 60 s, Esc | the letter and the AutoPlay prompt of the generated CD |
| all cases | `installer-start` `^\[win32\] start pid=(?P<inst>\d+) exe=[^\n]*?(?i:<entry>) ` 300 s | the `exe=` spelling of the first process (CD path, case) |
| all cases | `installer-exit` `exit pid=<<inst>> code=00000000 reason=normal`, 600 s (authored), 1200 s (local-only); whole case 2400 s (authored), 3000 s | installer duration under TCG |
| local-only | `installer-ui` `[desktop] window pid=... state=shown` 180 s; the wizard (`focus` regexes, Enter on every application window, `idle` 4 s, `max` 40 presses, Files windows closed) | copied from `acc-installshield5`/`acc-uninstall-win32`; per-family pages differ |
| `acc-installer-restart` | the step `restart-processed`: `[win32] restart begin flags=2`, the `ONCE.EXE`/`EX.EXE` starts, `[win32] restart complete handed=3` (RunOnce `Cleanup`, RunOnceEx `Line1` and the `dll|function` `Line2`, which starts no process) (`since: boot`, 300 s) and the 10 s settle | the desktop's boot-time pass (`win32_restart.c`) and the w32srv log lines are read from source, never seen on the serial line; whether the boot pass runs before the logon template's last record |
| `acc-installer-restart` | the restart steps copy `acc-safe-restart-shutdown` (240 s power, 120 s RESET) and `resets: 1` | |
| `acc-installer-restart` | `SHELLAUD.LOG` facts (`text_absent`): version `0xC0000A04`, `GetTempPath` `C:\WINDOWS\TEMP\`, `drive_c` 3, `drive_q` 1, `GetDiskFreeSpace` without a backslash fails with 3, `MoveFileEx` delayed fails with 120, `volume_fs` FAT32 | the QEMU volume, not the H1 fixture, answers (a divergence fails the case with the line) |
| `acc-installer-progman` | `[win32] progman op=CreateGroup group=Ciuki Audit`, `op=AddItem group=Ciuki Audit item=Audit Item` (120 s); Start menu link target `ONCE.EXE` (or `<foreign>`) | prefix of the w32srv log on the serial line |
| `acc-installer-relative-child`, `-shellexec-dir` | 300 s to the start record of `COMPAT.EXE`; `shellexec-dir` polls 60 s for the child's file | |
| `acc-installer-dos-from-win32` | three DOS runs of at most 120 s each; the batch and `command.com /c` write into the current directory `C:\WINDOWS\TEMP` (`BAT.TXT`, `CMD.TXT`): whether the DOS Box's current directory maps to that folder (the DFV2 drive mapping, `fx-dosfromwin.md` section 4) and whether `command.com` resolves by bare name | the DOS Box needs the desktop |
| `acc-installer-shellexec-dir` | `compat.exe shellexec strict`: `WinExec` of the `idle` child must return after `CC-five.TXT` exists and before `CC-five.END` (3 s timer): the 3 s margin against the T23's process start | how long a TCG process start takes before the child reaches its first GetMessage (the wait is capped at 30 s by `wait_input_idle`) |
| `acc-installer-dos-pipe` | step `dos-run-stdio`: `[win32] dos agent pid=N kind=1` and the desktop line `dos run pid=N flags=1 result=0` (matched with or without `[user N]`/`[desktop]` decoration, it is a bare `fprintf` of `apps/desktop/client.c`); `PIPE.EXE` waited for 120 s, then `ReadFile` to end of file | the exact prefix of the desktop line on the serial capture; whether DOS_PIPE's pipe mode returns `ciuki` on the first read of handle 0 (the check accepts `got:ciuki` followed by anything) |
| `acc-installer-win16-winexec-bat` | `started` is the start record of `WINEXEC.EXE` (the Win16 host process: there is no PE child), `dos-run-batch` waits for `kind=2`; the setup polls 60 s for `C:\WINDOWS\TEMP\W16BAT.TXT`; the batch writes it as `D:\WINDOWS\TEMP\W16BAT.TXT` because a Win16 task cannot set the DOS session's current directory (the host `C:` is `D:` to DOS, `dos_guest_drive`) | whether the Win16 host's start record names the NE and exits 0, whether the DOS session's `D:` really is the host `C:` for a `COMMAND.COM /C` batch |
| `acc-installer-win16-winexec-pe` | `started` is the start record of `CHILD16.EXE` (not of the Win16 host); its exit 0 is `completed`; `W16.LOG` | how a Win16 task and its Win32 child appear on the serial line |
| `acc-installer-nsis3-authored` | silent `/S`, `uninstall.exe` present without a pinned hash, `Readme.lnk` target `payload.txt` | |
| disk checks | evaluated on the overlay after the final shutdown (`Start > Shut Down > Shut down`, 240 s power, 120 s off) | |

## Round 3 (2026-11-19: WaitForInputIdle, DOS pipe case, Win16 batch case)

### WaitForInputIdle with Windows semantics

Sources read on 2026-11-19:

- Microsoft Learn, [WaitForInputIdle](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-waitforinputidle):
  waits "until the specified process has finished processing its initial input and is waiting for user input with no input pending, or
  until the time-out interval has elapsed"; "If this process is a console application or does not have a message queue,
  WaitForInputIdle returns immediately"; `INFINITE` does not return until the process is idle; WAIT_FAILED on error.
- Microsoft Learn, [WinExec](https://learn.microsoft.com/en-us/windows/win32/api/winbase/nf-winbase-winexec): "returns when the started
  process calls the GetMessage function or a time-out limit is reached".
- Wine 10.0 (`wine-10.0` tag): `server/process.c` (`init_process_done`): every process whose image subsystem is not
  `IMAGE_SUBSYSTEM_WINDOWS_CUI` gets an idle event at creation, before any thread has a queue; `server/queue.c`
  (`check_thread_queue_idle`, `get_message`): the event is set when a thread of the process waits for input (GetMessage/WaitMessage/
  MsgWait with nothing pending) or calls PeekMessage without `PM_NOYIELD` on an empty queue; `dlls/win32u/message.c`
  (`NtUserWaitForInputIdle`): no event (a console process) is `WAIT_FAILED`, otherwise it waits on the process handle and the idle
  event while servicing sent messages; process exit ends the wait (Wine returns 0 then).

The documented "does not have a message queue" sentence describes a process that is a GUI process that will never get one; for a
GUI-subsystem process that has not created its queue *yet* the reference implementation (and Windows 95/98's `WinExec`) waits.
fx-q3hang had chosen the opposite for a child with no queue yet (`ERROR_NOT_GUI_PROCESS` at once, `message.c` "process_has_queue");
the lead's round 3 decision replaces it. The kernel rule now (`src/kernel/proc/win32/message.c`, `W32_MSG_INPUT_IDLE` with a process
token):

| Child | Answer |
| --- | --- |
| console subsystem | `WAIT_FAILED`, `ERROR_NOT_GUI_PROCESS` (1471) |
| invalid or closed handle, exited process | `WAIT_FAILED`, error 6 (the USER loop ends the wait at the exit instead of running out the time-out) |
| GUI subsystem, idle latch set | 0 |
| GUI subsystem, latch not set (no queue yet, input pending, or only polling with `PM_NOYIELD`) | `WAIT_TIMEOUT`: the USER loop (`sdk/win32/user32/upper.c`) keeps pumping sent messages and asks again until the latch, the time-out, the exit or the handle's closing |

The latch itself is unchanged: a thread of the process with a queue and an empty whole queue waiting in GetMessage/WaitMessage/
MsgWait (`wait.c`) or calling a yielding PeekMessage (`W32_MSG_INPUT_IDLE` with `tid`). `WinExec`/`LoadModule` keep their 30 s cap
(`wait_input_idle` in `sdk/win32/kernel32/process.c`; comment updated). No ABI change: `abi.h`, `abi_layout_test.c` and the API
reference are untouched (the `w32_transport.h` edit is a comment); no new syscall, record or message number.

Tests that fail on the old code (base `740e66d3a`, test files copied onto a clean worktree):

| Test | What it checks | On the old code |
| --- | --- | --- |
| `tests/host/win32/user32/user32_test.c` `test_input_idle` (`tests.host.win32.user32.test_user32...test_production_user32`) | a GUI child with no queue: `WaitForInputIdle(h,0)` and `(h,25)` give `WAIT_TIMEOUT` after the full 25 ms; `INFINITE` returns 0 when the child reaches its first wait (40 ms later); the latch stays; an exit during a 5 s wait ends it with error 6 after about 30 ms; the earlier queue-present cases | `WAIT_FAILED`/1471 at the first check (`user32_test.c:3268`) |
| `tests/host/win32/kernel_core_test.c` (`tests.host.win32.test_kernel_core...test_production_mechanisms`) | the same rule on real child processes from `w32_process_call`: no queue yet `WAIT_TIMEOUT`, latch 0, console 1471, exited and closed handle error 6 | `kernel_core_test.c:884` fails (1471) |

### Cases added in round 3

- `acc-installer-shellexec-dir` now runs `compat.exe shellexec strict`: the GUI child (`compatchild.exe ... idle`) writes `CC-five.TXT`,
  arms a 3 s timer and waits in GetMessage, writes `CC-five.END` when the timer message arrives. `WinExec` must return after the first
  file and before the second: the check `winexec-gui-child` fails with "returned before the child's file existed" or "returned only
  after the child ended". Without `strict` (the H1 twin) the wait is only recorded in `COMPAT.INFO`: H1 has one GUI queue and answers
  the cross-process query with an error (`h1_game.c`), so the twin cannot judge it
  (`test_compat_strict_winexec_needs_the_kernel_input_idle` proves the check names itself on H1).
- `acc-installer-dos-pipe` (`compat.exe dospipe`; fx-dosfromwin part 6 (d)): two `CreatePipe` pairs with inheritable handles, `"ciuki\r\n"` written
  to the input pipe, `STARTF_USESTDHANDLES` for `PIPE.EXE` (a 573-byte MZ file: reads handle 0 once, writes `got:` and the data to handle 1,
  exit code 5; the 61 code bytes are listed with their NASM source in `scripts/win32/compat_fixture.py`), a 120 s wait, then `ReadFile` to end of
  file. Checks `dos-pipe-stdout` (`got:ciuki` prefix) and `dos-pipe-exit-code` (5). QEMU only: H1 has no native descriptors (`CreatePipe` fails) and
  no DOS Box; `test_compat_dospipe_needs_the_desktop_dos_box` proves the report names both checks. The CreatePipe/std-handle plumbing is
  tested by `tests/host/win32/console_test.c`, the agent by `test_dosagent` and `kernel_core_test` `test_dos_spawn`. The case adds the step
  `dos-run-stdio` (`[win32] dos agent pid=N kind=1` and the desktop's `dos run ... flags=1 result=0`).
- `acc-installer-win16-winexec-bat` (`D:\WIN16\WINEXEC.EXE bat`; fx-dosfromwin part 6 (e)): the Win16 setup WinExecs `D:\WIN16\SETUPW.BAT` by full
  path (`@ECHO ok>D:\WINDOWS\TEMP\W16BAT.TXT`: a Win16 task has no `lpCurrentDirectory` and INT 21h/3Bh is not in the harness, so the batch names its
  output itself; the DOS session sees the host `C:` as `D:`) and polls for the file for a minute. `W16B.LOG`: `OK winexec-bat`, `OK bat-output`,
  `DONE 0`. Host twin `Win16WinExecTests.test_winexec_of_a_batch_reaches_createprocess` (`bat nowait`): the quoted `"D:\WIN16\SETUPW.BAT"`
  reaches CreateProcess with `show=1`; on the old `winexec16.c` the `bat` argument does not exist (the PE is launched). Needs the pinned
  Open Watcom installer to master the CD, like the PE case.

### Pre-existing failure compared with the base

`tests.host.test_acc23_inputs...test_changed_recipes_require_fresh_lead_review` fails identically (`assertFalse(plan['verified'])` at
`test_acc23_inputs.py:176`, "True is not false") in this worktree and on a temporary clean worktree at `740e66d3a` (removed afterwards): it is
not caused by this lane (DOS gameplay recipe data, outside it).
