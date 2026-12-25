# fx-d3d89 round 2 item 2: the DirectX 8.1 runtime lane

Written 2026-12-08 (directive `docs/directives/fx-d3d89.md`, Round 2, item 2).
Status: **ported, registered and staged; not runtime-qualified.** The declared
DirectX level stays 7.0a (round 2 decision 1); this lane changes nothing in
`sdk/win32/include/w32/dxlevel.h`.

## What was done

The DirectX 8.1 components that the image did not have are built from the
pinned Wine 10.0 archive (`config/wine-pin.json`, commit
`b073859675060c9211fcbccfd90e4e87520dc2c2`, archive SHA-256
`c5e0b3f5f7efafb30e9cd4d9c624b85c583171d33549d933cd3402f341ac3601`), the same
way as the upper and help lanes:

- Script: `scripts/win32/wine_dx81.py`, output `build/win32/dx81`.
- Record: `config/wine-dx81.json` (recipe
  `d59169e758c1996b9afcab81167e89524199705910a8ec95aae332c06e4df0c9`,
  `identical_runs` 2, `runtime_qualified` false).
- Address interval: 0x75400000-0x75800000. It does not overlap the upper lane
  (0x74000000-0x74caf000), the Wine 9 graphics lane (0x75000000, record ends
  below 0x752f0000) or the help lane (0x75800000). The highest image ends at
  0x75765000.
- Modules (21):
  - DirectPlay 8: `dpnet`, `dpnaddr`, `dpnhpast`, `dpnhupnp`, `dpnlobby`,
    `dpvoice`.
  - DirectMusic: `dmusic`, `dmusic32`, `dmime`, `dmloader`, `dmstyle`,
    `dmsynth`, `dmband`, `dmcompos`, `dswave`, `dmscript`.
  - Others: `dsdmo` (DirectSound effect DMOs), `d3dxof` (X file loader),
    `d3drm` (Direct3D Retained Mode), `ddrawex` (DirectDraw Ex), `dxdiagn`
    (DxDiag provider).
- Build recipe: the upper recipe (fresh extraction, every upper patch plus
  0055 and 0056 with `--fuzz=0`, `make -j1` per module, fixed `-Wl,-base`,
  `llvm-objcopy --strip-all`, link maps).
- Image wiring:
  - `make upper` runs `wine_dx81.py cached-build` (Makefile:86).
  - `scripts/build_image.py:1540-1544` stages the PEs into the builtin store
    and `C:\WINDOWS\SYSTEM`, with `wine_dx81: True` rows
    (`scripts/win32/upper_dlls.py:35`).
  - It also adds the licence notices: the build record as
    `/system/licenses/WINE-DX81-build.json`, and the FluidSynth `AUTHORS` and
    `COPYING` (dmsynth links Wine's bundled FluidSynth, LGPL-2.1-or-later).
- Registration:
  - `apps/w32srv/dx81_defaults.inc` is generated from the PEs' `WINE_REGISTRY`
    resources (what each DLL's `DllRegisterServer` writes), plus two Wine
    `wine.inf` DirectMusic defaults.
  - `apps/w32srv/defaults.c:188` installs it once per version under
    `Software\CiukiOS\Components\DirectX81` and keeps values a hive already
    has.
  - `DllRegisterServer` is not run at boot because `__wine_register_resources`
    needs atl100.

### Numbered patches (listed in `third_party/wine/PATCHES.md`)

- `0055-directx81-msvcrt.patch` (SHA-256 `fc62b47a…bc33`):
  - Adds `msvcrt` to `IMPORTS` of the 21 modules and of `libs/fluidsynth`,
    giving one system MSVCRT, the 0004/0019 policy. Without it FluidSynth
    compiled with `_UCRT` and dmsynth failed to link
    (`___stdio_common_vfprintf`).
  - Gives `dlls/dmime/performance.c` an exact half-away-from-zero `round()`,
    because msvcrt.dll has no C99 `round`.
- `0056-directx81-win98-kernel32.patch` (SHA-256 `b13c8699…760e`) keeps the
  lane on the Windows 98 KERNEL32 surface:
  - FluidSynth's GLib shim (`libs/fluidsynth/glib.h`, upstream lines 83-100)
    used SRW locks, which arrived in Vista. Its mutex is now a critical
    section created on first use, and its condition wait uses
    `SleepConditionVariableCS`, which the CiukiOS KERNEL32 provides.
  - `dlls/dxdiagn/provider.c` (upstream lines 36, 363-452) used PSAPI
    `EnumProcesses`/`K32*`. NetMeeting detection now goes through Toolhelp
    (`CreateToolhelp32Snapshot`, `Process32First/Next`). Only the last path
    component of `szExeFile` is compared, so both a full path and a bare
    name match.
  - The `SetThreadDescription` calls in `dmime`/`dmsynth` worker threads are
    dropped (Windows 10 1607 API, a W21 stub in CiukiOS), as 0038 does for
    WININET.

## Sources

Wine 10.0 (the pinned archive; line numbers are upstream):

- `loader/wine.inf.in` `[DirectX]` lines 452-482. It writes `GMFilePath`
  (`%12%\gm.dls`), the DirectMusic `DefaultOutputPort` and `SoftwareSynths`
  description, and DirectPlay 4 (not DirectPlay 8) service-provider keys,
  including `NATHelp`.
- `dlls/dpnet/dpnet.rgs` registers `DirectPlay8\Service Providers\DPNSPWinsockTCP`.
- `dlls/dpnet/address.c:152-166`: `BuildFromURLW/A` are stubs that return
  `DPN_OK` without parsing. `SetEqual`, `IsEqual` and `Clear` (227-250) are
  stubs too.
- `dlls/dpnhpast/main.c:37,46-49`: `DirectPlayNATHelpCreate` returns
  `E_NOTIMPL` and `DllGetClassObject` returns `E_FAIL`. `dpnhupnp` is the same.
- `dlls/d3drm/d3drm.c:2342-2349`: `DllGetClassObject` returns
  `CLASS_E_CLASSNOTAVAILABLE`. Applications use `Direct3DRMCreate`
  (d3drm.c:2322).
- `dlls/dmloader/loader.c:23-47,885-905`: the GM collection comes from
  `GMFilePath`. Otherwise it uses `\??\unix` SoundFont paths, which do not
  exist on CiukiOS.
- `dlls/dmusic/dmusic.c:396-419` reads `DefaultOutputPort`. Wine 10's
  `dlls/dmusic/collection.c` and `soundfont.h` parse SF2 as well as DLS.
- `dlls/dxdiagn/provider.c` (upstream lines):
  - 552: `CoCreateInstance(CLSID_WbemLocator)`.
  - 745-747: its failure fails the system-information tree.
  - 1617 and 1738: `CLSID_FilterMapper2` and `CLSID_SystemDeviceEnum`.
  - 1893: any tree failure fails `IDxDiagProvider::Initialize`.

Microsoft:

- SRW locks require Vista:
  <https://learn.microsoft.com/en-us/windows/win32/api/synchapi/nf-synchapi-acquiresrwlockexclusive>
- `EnumProcesses` and the `K32*` PSAPI names in KERNEL32 (`PSAPI_VERSION` 2,
  Windows 7):
  <https://learn.microsoft.com/en-us/windows/win32/api/psapi/nf-psapi-enumprocesses>
- `SetThreadDescription` requires Windows 10 1607:
  <https://learn.microsoft.com/en-us/windows/win32/api/processthreadsapi/nf-processthreadsapi-setthreaddescription>
- `PROCESSENTRY32`:
  <https://learn.microsoft.com/en-us/windows/win32/api/tlhelp32/ns-tlhelp32-processentry32>
  The current page documents `szExeFile` as the executable's name. The patch
  compares only the last path component, so it does not depend on the
  Windows 9x form.
- DirectSound effects through DMOs (`SetFX`, the `GUID_DSFX_*` classes that
  dsdmo registers):
  <https://learn.microsoft.com/en-us/previous-versions/windows/desktop/ee418145(v=vs.85)>
  and <https://learn.microsoft.com/en-us/previous-versions/windows/desktop/ee416770(v=vs.85)>
- WMI on Windows 98 and 98 SE is not installed by default: Knowledge Base
  322363 (archived:
  <https://ftp.zx.net.nz/pub/archive/ftp.microsoft.com/MISC/KB/en-us/322/363.HTM>),
  and
  <https://learn.microsoft.com/en-us/windows/win32/wmisdk/operating-system-availability-of-wmi-components>.

Titles:

- A title that needs `dpnhpast.dll`: ReactOS
  <https://jira.reactos.org/browse/CORE-15946>.
- The Grand Theft Auto III / Vice City "DirectX 8.1" message tied to
  DirectPlay: <https://www.trishtech.com/?p=27245> and Rockstar support
  <https://support.rockstargames.com/articles/2PFq0V56yMwaBSZdN9aI2O>.

The redistributable is the owner's private copy of DX81Redist.exe SHA-256
5ddc1a8e204381254dc5d65f406584787155983adf245a75000dcd0d2efb04c6,
DirectX.cab, and its INF files. Only file names, section names and key names
are cited here; no content is copied.

- `dxdllreg.inf`: the DLLs whose `DllRegisterServer` it runs.
  - `[DirectX8_Retail]`: dinput8 and the DirectMusic DLLs.
  - `[DSound_RegisterDll]`: dsdmo.
  - `[DShow_RegisterDll]`: amstream, devenum, mswebdvd, qasf, qcap, qdv,
    qdvd, qedit, quartz, l3codecx.ax, mpg2splt.ax.
  - `[DXTrans_RegisterDll]`: dxtrans, dxtmsft.
  - `[DINPUT_RegisterDll]`: dinput.
  - `[DPLAY_RegisterDll]`: dpvoice, dpvacm, dpvvox, dpnet, dpnlobby, dpnaddr,
    dpnwsock, dpnmodem, dplayx, dpnhupnp, dpnhpast.
- `directx.inf:645` writes `GMFilePath` = `%10%\system32\drivers\gm.dls`, and
  `directx.inf:351,413` install `gm16.dls` as `gm.dls`.
- `dplay8.inf:9` writes `DirectPlay\Compat1`. Wine's `wine.inf` does not
  write it, so CiukiOS does not either.

## Registration decisions

- **Written:** each registering DLL's own `WINE_REGISTRY` rows, which are 15
  DLLs and 70 classes:
  - d3dxof 1, ddrawex 1, dmband 2, dmcompos 5, dmime 15, dmloader 2,
    dmscript 10, dmstyle 9, dmsynth 2, dmusic 2, dpnet 7, dpvoice 3, dsdmo 9,
    dswave 1, dxdiagn 1.
  - dpnet's `DPNSPWinsockTCP` provider keys.
  - Wine's `DefaultOutputPort` and `SoftwareSynths` description.
  - `%MODULE%` becomes `C:\WINDOWS\SYSTEM\<dll>`.
  - The generated table has no valued-key clashes with the other default
    tables.
- **Not written:**
  - `dpnaddr`, `dpnlobby`, `dmusic32`, `dpnhpast`, `dpnhupnp` and `d3drm`
    have no registration resource in Wine.
  - DirectPlay 8 keys that `wine.inf` does not write (`dplay8.inf`'s `Compat1`
    and its voice keys).
  - The DirectPlay 4 `NATHelp` value. It belongs to the DirectPlay 4 provider
    keys that the upper lane's `dplayx` owns, and it names `dpnhupnp.dll`,
    whose NAT helper is an upstream stub.
  - `GMFilePath`: the image has no `gm.dls` (owner decision below).

## DirectX 8.1 redistributable file list

DirectX.cab holds 379 distinct names (all languages).

**Program files**

| Files | Status |
| --- | --- |
| dpnet, dpnaddr, dpnhpast, dpnhupnp, dpnlobby, dpvoice | **Ported** (this lane) |
| dmusic, dmusic32, dmime, dmloader, dmstyle, dmsynth, dmband, dmcompos, dswave, dmscript | **Ported** (this lane) |
| dsdmo, d3dxof, d3drm, ddrawex | **Ported** (this lane) |
| msvcrt | In the image: Wine 10.0 upper lane |
| dplay, dplayx, dpwsockx | In the image: Wine 10.0 upper lane |
| d3d8 | In the image: Wine 9 graphics lane (`config/wine9-d3d.json`), not yet qualified (fx-d3d89 round 1) |
| ddraw, dinput, dinput8, dsound | In the image: CiukiOS core implementations |
| quartz | In the image: CiukiOS's own ActiveMovie graph |
| d3dim, d3dim700 | Not ported. Wine 10.0 has only a stub spec with no code, and CiukiOS ddraw provides Direct3D up to 7 itself |
| d3dpmesh, d3dramp | Not ported: not in Wine (D3DRM progressive mesh, ramp rasterizer) |
| ddraw16, dmusic16, vidx16 | Not ported: 16-bit; the Win16 subsystem is after the 1.0 Beta (dev diary 2026-10-20-08) |
| amstream, devenum, msdmo, qasf, qcap, qdvd, qedit, mciqtz32, ksuser, ksproxy.ax, l3codecx.ax | Not ported: DirectShow/DirectX Media. Wine has them, partly as stubs. They depend on how CiukiOS's own quartz is extended (decision below) |
| mswebdvd, qdv, qedwipes, mpg2splt.ax, ksolay.ax, dxtmsft | Not ported: not in Wine |
| dxtrans | Not ported: Wine stub only |
| dx8vb | Not ported. Wine has a class factory with stub objects (DirectX 8 for Visual Basic) |
| dx7vb | Not ported: not in Wine |
| dpnwsock, dpnmodem, dpvacm, dpvvox | Not ported: not in Wine. Wine's dpnet registers its TCP/IP provider itself; voice codecs are absent |
| dpwsock, dpmodemx, dpserial | Not ported: not in Wine (DirectPlay 4 legacy providers; dpwsockx is in the image) |
| dsound3d, dsdmoprp | Not ported: not in Wine (Windows 9x 3D-audio helper, DMO property pages) |
| diactfrm, dimap | Not ported: not in Wine (DirectInput action-mapper UI and maps) |
| gcdef, gchand, pid | Not ported: not in Wine (game-controller property pages, HID PID) |
| joy.cpl | Not ported. Wine has it; it is a control-panel question for CiukiOS's input stack |
| dxdiag.exe | Not ported. Wine has it, and it needs dxdiagn's Initialize, which fails without WMI (gap 3) |
| dplaysvr.exe, dpnsvr.exe, dpvsetup.exe | Not ported. In Wine, dplaysvr is a DirectPlay 4 lobby server process, and dpnsvr and dpvsetup are stubs |
| ddhelp.exe, dpvhelp.exe, dxdllreg.exe, dxmigr, migrate.dll | Not applicable: Windows 9x setup and migration helpers. CiukiOS registration is `apps/w32srv` defaults |
| ddraw.vxd, dinput.vxd, dsound.vxd, quartz.vxd, joyhid.vxd, msanalog.vxd, vjoyd.vxd, mciqtz.drv, msjstick.drv, dxapi.sys, gameenum.sys, hidgame.sys, ks.sys, ks98.sys, ksse.sys, mskssrv.sys, mspclock.sys/.98/.se, mstee.sys, stream.sys, stream98.sys, swenum.sys, swenum98.sys, swenumse.sys | Not applicable: Windows 9x VxD/WDM drivers; the CiukiOS kernel owns its drivers |

**Data files**

| Files | Status |
| --- | --- |
| gm16.dls | Not shipped: Microsoft's General MIDI set. The DirectMusic GM collection is an owner decision (below) |
| 39 `.ini`, 147 `.png` | Not shipped: DirectInput action-mapper device images |
| 15 `.hlp`, 15 `.chm` | Not shipped: help files |
| 37 `.inf`, 15 `.cat`, license.txt, gmreadme.txt, `errors.` | Not shipped: setup data |

## Evidence

All of it is host evidence. Providers were the read-only beta-img53L
outputs:

- `CIUKI_DX81_CORE=…/CiukiOS-wt-beta-img53L/build/apps/win32`,
  `CIUKI_DX81_STAGED=…/staged`, `CIUKI_DX81_UPPER=…/build/win32/upper`,
  `CIUKI_DX81_D3D=…/build/win32/d3d9`.
- This worktree's combase differs from that upper record (fx-comclean), so
  the beta staged store is the input.

`tests/host/win32/dx81/test_dx81.py` has 13 tests:

- **Record and wiring:** the recipe, patches, Makefile and image builder,
  and the registration table.
- **Build:** the output equals the record and the registration regenerates
  from it. The PEs import msvcrt.dll only (no ucrtbase, `api-ms-`, msvcrNN),
  and no SRW, `K32*`/PSAPI or `SetThreadDescription` imports.
- **Imports:** 819 imports of the 21 PEs resolve against the real core,
  upper and Wine 9 PEs. None ends at a W21 stub.
- **Staging:** into a copy of the staged store (97 to 118 entries; every
  provider hash is checked). It refuses a shadowed builtin and a changed
  provider.
- **H0:** the production loader binds every PE (no PE code runs). DllMain
  attach and detach are balanced.
- **H1:** every DllMain of the 21 PEs runs i386, confined, and returns TRUE.
- **H1 runtime probe:** `dx81_probe.c` runs on the installer runtime with
  the registry that the real `apps/w32srv/defaults.c` seeds.
  - Every DLL loads by name, `dpnhpast.dll` included.
  - All 15 registering DLLs activate one class each through
    `CoCreateInstance`.
  - An unregistered CLSID returns `REGDB_E_CLASSNOTREG`.
  - `Direct3DRMCreate` returns S_OK.
  - `DirectPlayNATHelpCreate` returns `E_NOTIMPL` (upstream stub).
  - `IDirectPlay8Address` SetSP/GetSP/GetURLA work. BuildFromURLA is the
    upstream stub.
  - d3dxof registers and parses a template.
- **Wine conformance:** Wine 10.0's own units, 22 units of 16 programs, each
  in a confined process on H1. Outcomes are recorded in
  `build/host/win32/dx81/conformance.json`, not asserted:

| Unit | Outcome | Executed / failures / skipped | Cause of failures |
| --- | --- | --- | --- |
| d3dxof | completed | 192 / 0 / 0 | |
| d3drm:vector | completed | 31 / 0 / 0 | |
| dpnet:address | completed | 120 / 0 / 0 | |
| dmloader:loader | completed | 90 / 0 / 1 | |
| dsdmo | completed | 2973 / 10 / 0 | `E_NOTIMPL` on parameter paths: upstream stubs |
| dmsynth | completed | 258 / 7 / 1 | no DirectSound device on H1 |
| dmband, dmcompos, dmscript, dmstyle, dswave | completed | 174/6, 198/14, 142/7, 687/48, 38/3 | checks Wine itself marks `todo_wine`, for example dmband.c:140 (a private interface) and the `IDirectMusicTrack8_*` block from dmband.c:351 |
| dpnet:client, server, thread | completed | 198/23, 42/6, 56/9 | no network or session host on H1 |
| dpvoice:voice | completed | 96 / 8 / 1 | voice `Initialize` returns `E_NOTIMPL` (upstream) and there is no session |
| dxdiagn:provider | completed | 11 / 3 / 1 | `Initialize` returns `REGDB_E_CLASSNOTREG`: no WMI (gap 3) |
| dxdiagn:container | completed | 0 / 0 / 12 | the same: the root container cannot be created |
| d3drm:d3drm | crashed in the test | | no Direct3D device on H1 (`DDERR_NODIRECTDRAWHW`); the test dereferences the null device |
| ddrawex:ddrawex, surface | crashed in the test | | `DDERR_NODIRECTDRAWHW` |
| dmime | crashed in the test | | audio failed to initialize (`DSERR_NODRIVER`) |
| dmusic | crashed in the test | | `SetDirectSound` gives `DSERR_NODRIVER` and `CreatePort` fails |

The runner does not set `WINETEST_PLATFORM=wine`, so checks that Wine marks
`todo_wine` count as failures, as they do on Windows. The `todo` column is
therefore 0.

Every crash is at an address inside the test executable, right after a
failed precondition: no display or sound device on the host runtime. None is
inside a lane DLL. These units run on the guest only.

Registry: `tests/host/win32/registry_test.c` `dx81_component`, in the
lifecycle case. It checks:

- One class of each registering DLL is in `C:\WINDOWS\SYSTEM`.
- The DPNSPWinsockTCP provider, `DefaultOutputPort` and `SoftwareSynths`
  keys exist, and `GMFilePath` does not.
- A hive installed before the component gets it once.
- An application's own server value is kept on rerun.

The registry `faults` case: the DX81 classes grow the SYSTEM hive from
349879 to 479359 bytes. Under ASan that took the case from 336 s to 668 s,
past its 600 s limit.

- The interior sample stride went from 211 to the prime 457. The header and
  both 1024-byte edges are still cut at every byte, and
  `REGISTRY_EXHAUSTIVE=1` still cuts everything.
- The whole registry suite then passes in 471 s.
- fx-d3d89 round 4 (decision 4, options 3 and 2): the interior stride is
  now size-proportional, the smallest prime of at least interior/800 (599
  for the 479,624-byte hive): 2,847 cuts, 451 s. A 5,722-byte fixture hive
  is cut at every byte (1.9 s). `REGISTRY_EXHAUSTIVE=1` (about 20 h) is
  split by `REGISTRY_EXHAUSTIVE=k/n`.

### Round 3 re-run on this tree's own outputs (2026-12-09)

Directive fx-d3d89 round 3, item 1. The providers are this worktree's
own outputs, not beta-img53L's, so the `CIUKI_DX81_*` variables are unset.
The commands are those of `make apps` and `make upper` (Makefile
lines 79-86). The cap is `nice -n 19 timeout`, not systemd-run, as the lane
rules require. Logs are in `build/codex/d3d89-r3/item1/`.

1. `scripts/build_sdk.sh` and `apps/build_apps.py` (`--jobs 2`) built the
   SDK and the core builtins into `build/tools/ciuki-sdk` and
   `build/apps/win32`.
2. `scripts/win32/wine9_d3d.py` built the Wine 9 graphics lane twice from
   the archive. The stripped PEs were byte-identical, and `--record`
   wrote `config/wine9-d3d.json` (patch `ed159c32…`).
3. `wine_upper.py cached-build` rebuilt 32 upper PEs. It refreshed the
   core-DLL hashes in `config/wine-upper.json`:
   - `ddraw.dll`, `opengl32.dll` and `user32.dll` changed on this branch.
   - `kernel32.dll`'s sources changed in fx-followups8, after the record's
     last refresh (fx-comclean round 2).
   - `ntdll.dll`'s sources did not change; the cause of its new hash was not
     traced.

   The image's upper step makes this refresh on every build.
4. `wsh.py --cached`, `wine_help.py cached-build` and
   `wine9_d3d.py --cached` ran next.
5. `wine_dx81.py cached-build` adopted the 21 DirectX 8.1 PEs already
   present, which reproduce `config/wine-dx81.json` (recipe unchanged).
6. The image's staging steps before DirectX 8.1 (`build_image.py`
   1524-1536, run alone; no image built) wrote `build/apps/win32/staged`:
   97 entries.
7. `wine_dx81.py audit` gave `binding_passed` true, nothing missing, no
   unresolved forwarder and no PE bound to a W21 stub.
8. `tests.host.win32.dx81.test_dx81`: 13 tests, OK, none skipped.
   - The import closure is again 819 imports of the 21 PEs, against this
     tree's core, upper and Wine 9 PEs.
   - Staging goes from 97 to 118 entries.
   - The H0, H1 and runtime-probe results equal round 2's.
   - The 22 conformance units give the same outcomes as the table above,
     unit for unit. The five crashed units crash in the test executable,
     as before.

The conformance programs are round 2's: built on 2026-12-08 from the same
recipe. `wine_dx81.py cached-build` removes the lane's `source/` and
`objects/` after adopting the PEs, so `conformance-build` exited 1 ("no
patched source"). Rebuilding them needs a full lane build with `--keep`.
Only the DLLs under test are this tree's.

## Gaps and decisions

1. **Not runtime-qualified.** Every DLL is `qualified: false` until the guest
   gate on the trial machine. The DirectX level stays 7.0a.
2. **DirectMusic GM collection (owner decision).**
   - Without `GMFilePath`, dmloader falls back to `\??\unix` paths and finds
     no GM collection. MIDI segments that do not ship their own DLS play
     without instruments.
   - Options: point `GMFilePath` at the image's SoundFont
     (`/system/soundfonts/fluidr3_ciuki.sf2`; Wine 10's dmusic parses SF2),
     or ship a free DLS.
   - Microsoft's `gm16.dls` is not redistributable outside DirectX.
3. **dxdiagn `Initialize` needs WMI.** Wine's system-information tree fails
   without `CLSID_WbemLocator` (upstream provider.c:552,745). The
   DirectShow-filters tree needs `SystemDeviceEnum` and `FilterMapper2`.
   Windows 98 has no WMI by default (KB 322363). Two options:
   - A numbered patch making the WMI processor information and the DirectShow
     tree optional (fall back to `GetSystemInfo` and the registry).
   - Porting WMI and devenum.
   Lead decision.
4. **Upstream stubs that DX 8.1 titles can reach:**
   - The DirectPlay 8 NAT helpers (`dpnhpast`/`dpnhupnp` create nothing).
   - `IDirectPlay8Address::BuildFromURL` does not parse.
   - `SetEqual`, `IsEqual` and `Clear` are stubs.
   - DirectPlay Voice `Initialize`.
   GTA III and Vice City only check for the files. Online DirectPlay 8
   sessions need the URL parsing.
5. **dsdmo through `IDirectSoundBuffer8::SetFX`:** the CiukiOS core dsound
   path to these DMOs is not verified on host.
6. **DirectShow/DirectX Media and the remaining redistributable files:** see
   the table. Porting Wine's devenum/msdmo/amstream/qedit next to CiukiOS's
   own quartz is a scope decision.
