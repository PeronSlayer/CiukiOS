# fx-inst-shellreboot — what installers do to the shell and at restart, audited call by call

Directive: `docs/directives/fx-inst-shellreboot.md` (lane 7 of fx-instcensus). Host evidence only (the H1 adapter and
the host suites); the QEMU cases below are proposals for the lead. This record concerns Windows 95/98 Win32 installers
and their 16-bit stubs; Windows NT's NTVDM is not involved.

## Method

1. Every call the directive names was compared with the Windows 98 SE value in a primary source, then with the CiukiOS
   code that answers it (table below).
2. `tests/host/win32/installers/census.py` now records `shell`: counts of the audited calls an installer made, read from
   the H1 service trace (FILE paths and actions, registry key components, PROGMAN and SHUTDOWN requests; no installer text).
   It is the "H1 trace" of the census; unit test `test_census_shell.py` (the constants are checked against
   `w32_core.h` and `server.h`).
3. The divergences found were fixed once, each with a host test that fails on the old code.
4. An authored installer-style probe (`tests/win32/fixtures/installers/shellaudit.c`, no commercial bytes) makes the
   calls and leaves the registrations; `test_shellreboot.py` runs it on the production DLLs in H1 and drives the
   production restart.

## Sources

| Subject | Source |
| --- | --- |
| Program Manager DDE (commands, Groups, selected group) | Platform SDK "Command-String Interface"; KB Q138800, Q102575 (already the basis of f5-07B, `f5-07b-shell.md`) |
| Windows 98 groups map to Start menu folders; setup DDE timeout | Resource Kit chapter 25 (`build/rskt/wrkc25_2.htm`, `wrkc25_6.htm`) |
| WININIT.INI `[rename]` (8.3 names only, `NUL=`, `dest=source`, retired as WININIT.BAK, not for directories) | Microsoft KB Q140570, https://techshelps.github.io/MSDN/KB/Source/win32sdk/q140570.htm |
| MoveFileEx(DELAY_UNTIL_REBOOT) unsupported on Windows 95/98 | same KB ("Windows 95 does not implement MoveFileEx()"); Inno/NSIS write WININIT.INI on 9x |
| Startup key order on Windows 95/98/Me | Microsoft KB 179365, https://ftp.zx.net.nz/pub/archive/ftp.microsoft.com/MISC/KB/en-us/179/365.HTM |
| RunOnceEx (Windows 98 and Me, Desktop Update) | Microsoft KB 232509, https://ftp.zx.net.nz/pub/archive/ftp.microsoft.com/MISC/KB/en-us/232/509.HTM |
| GetTempPath on Windows 95/98 | Platform SDK GetTempPath Remarks, https://techshelps.github.io/MSDN/WINBASE/devdoc/live/pdwbase/filesio_78fc.htm |
| Default Windows 98 environment (`tmp=temp=c:\windows\temp`) | Resource Kit chapter 5 (`build/rskt/wrkc05_4.htm`) |
| GetDiskFreeSpace on 95/98 (2 GB, 65536 clusters, trailing backslash) and GetDiskFreeSpaceEx | Microsoft KB 231497, https://ftp.zx.net.nz/pub/archive/ftp.microsoft.com/MISC/KB/en-us/231/497.HTM; Wine 10.0 `dlls/kernel32/tests/drive.c` (`total_clusters <= 65535` on 9x) |
| Uninstall key, Add/Remove Programs | Resource Kit chapters 25 and 31, KB 247515 (see `fx-accuninst.md`) |
| Autorun `open=`/`icon=`, AutoPlay | `desktop-folder.md` (fx-autorun), `sdk/win32/shell/icons.c` |

## Audit: the Windows 98 SE value against CiukiOS

| Call or behaviour | Windows 98 SE | CiukiOS | Result |
| --- | --- | --- | --- |
| Program Manager DDE: CreateGroup, ShowGroup, AddItem, ReplaceItem, DeleteItem, DeleteGroup, Reload, ExitProgman, `Groups`, group request, selected group shared | Q138800 / Q102575 | `apps/w32srv/progman.c`, host cases `dde`, `groups`, `fixture` (`shell/test_shell.py`) | matches |
| Group name characters | FAT-invalid characters replaced | `sanitize()` replaces them with `_` | matches (a backslash in a group name is not turned into a sub-folder: no Windows 98 source found, see decisions) |
| `IShellLink` / `IPersistFile::Save`, `SHChangeNotify` | writes `.lnk`, notifies the shell | `sdk/win32/shell/link.c`, `execute.c`; NSIS and Jazz Jackrabbit 2 installs produce links (census) | matches |
| Uninstall key (`DisplayName`, `UninstallString`, `DisplayIcon`) | Add/Remove Programs list | `apps/control/programs.c`, `fx-accuninst.md`; census: NSIS writes all three values, Jazz 2 two | matches |
| `SharedDLLs` reference counts | plain DWORD values; the installer counts | the container is created (`defaults.c`), DWORD values persist across restart (`test_shellreboot.py`) | matches |
| `AddFontResource`, `Fonts` key, `WM_FONTCHANGE` | font loaded, message to top-level windows | `gdi32/font.c`, `user32/session.c` (`CIUKI_SYSTEM_FONT_PENDING`) | matches |
| `MoveFileEx(MOVEFILE_DELAY_UNTIL_REBOOT)` | fails (ERROR_CALL_NOT_IMPLEMENTED, 120) | 120 (`profile.c k32_delay_move`) | matches (`profile_test.c`, `test_shellreboot.py`) |
| `WININIT.INI [rename]` | processed at restart, retired as `WININIT.BAK`, 8.3 names only, `NUL=` deletes, not for directories | all but "long names ignored": CiukiOS also honours long names and `[DIRNUL]` (Resource Kit appendix D) | lenient superset, see decisions |
| `RunServicesOnce`, `RunOnce` (HKLM, HKCU) | order of KB 179365 | `restart.c` queues 0, 1, 2 | matches |
| **`RunOnceEx`** | sections alphabetical, `\|\|command` and `dll\|function\|args` values (KB 232509) | **not processed** | **fixed** |
| `ExitWindowsEx(EWX_REBOOT)` | restart; RunOnce processed on the next start | virtual restart, journal, f5-07B; census: Jazz Jackrabbit 2 asks for it | matches |
| `GetDriveType` (CD 5, fixed 3, floppy 2, absent 1) | | `files.c GetDriveTypeA`, `fx-emptydrive` | matches |
| `GetVolumeInformation` of a CD (label, `ERROR_NOT_READY` when empty, multi-disc `Disk2` checks) | | `files.c`, `fx-emptydrive` | matches (flag bits other than case/Unicode not verified against a 98 source) |
| Autorun `open=`/`icon=` | `open=` on insertion, `icon=` for the drive | `autoplay_content.c`, `icons.c` | matches (fx-autorun) |
| **`GetTempPath`** | TMP if it names an existing directory, else TEMP likewise, else the **current directory**; no USERPROFILE and no Windows-directory step; default environment `tmp=temp=c:\windows\temp` | TMP, TEMP, **USERPROFILE**, then `C:\WINDOWS\TEMP\`, never checking existence | **fixed** (`sdk/win32/kernel32/dirs.c`) |
| `GetTempFileName` | prefix 3 characters, 4 hex digits, `.TMP`, creates the file when unique is 0 | same | matches |
| `GetDiskFreeSpace` | at most 2 GB and 65536 clusters (KB 231497; Wine measured `<= 65535`), trailing backslash required, error otherwise | `files.c` caps the volume at 2^31-1 bytes and doubles the cluster until at most 65536; `"C:"` fails with 3 | matches (the 65535/65536 difference between the KB and the Wine measurement is inside the implementation's bound) |
| `GetDiskFreeSpaceEx` | exact | exact (`kernel32_file_wrappers.c`, `test_shellreboot.py`) | matches |

## H1 trace of the census (what each family reached in 60 s, per family)

`census.py --seconds=60 <ids>` over the lawful installers of `legacy/local/installers/` and the f5-17A workloads
(`CIUKI_IS5_UPPER` naming another tree's qualified Wine build). `disk` = `GetDiskFreeSpace/GetDriveType/
GetVolumeInformation` requests; `Fonts` hits are gdi32's own enumeration in every GUI process, not an installer call.
The run is a lower bound: a family that waits on a wizard page has not reached its registration step.

| id | stage | disk | progman | exit req. | registry keys opened/created | Uninstall values | wininit | links | Start menu dirs |
| --- | --- | ---: | --- | ---: | --- | --- | ---: | ---: | ---: |
| inno-4 / inno-5 | ui | 0 | – | 0 | uninstall 2 | – | 0 | 0 | 0 |
| nsis-2 | copied | 2 | – | 0 | uninstall 37, shell folders 3 | DisplayName, UninstallString, DisplayIcon | 0 | 2 | 0 |
| wise-32 | ui | 29 | – | 0 | shared_dlls 1 | – | 0 | 0 | 0 |
| wise-uplink | ui | 0 | – | 0 | shared_dlls 3 | – | 0 | 0 | 0 |
| msi-20 | ui | 4 | – | 0 | run_once 2 | – | 1 | 0 | 0 |
| vb6-runtime | started | 4 | – | 0 | – | – | 1 | 0 | 0 |
| dx81 / dx9c | ui | 11 / 0 | – | 0 | – | – | 0 | 0 | 0 |
| is5-pe / is-ar40 / is-ar505 / is-ar30-32 / isx2 | ui | 19 / 102 / 133 / 1 / 0 | – | 0 | – | – | 0 | 0 | 0 |
| iexpress-aoe | ui | 1 | – | 0 | – | – | 0 | 0 | 0 |
| winzipse-ut / winzipse-rct | ui / copied | 0 / 4 | – | 0 | shell folders 3 (rct); autorun.inf 1 (rct) | – | 0 | 0 | 0 |
| vendor-jazz2 | **completed** | 3 | – | **1** | uninstall 1, shell folders 5 | DisplayName, UninstallString | 0 | 5 | 2 |
| vendor-ta | copied | 3 | – | 0 | – | – | 0 | 0 | 0 |
| vise-q3 | ui | 4 | – | 0 | shell folders 4 | – | 0 | 0 | 0 |
| blizzard-diablo / blizzard-sc | ui | 0 / 73 | – | 0 | shell folders 1 (sc) | – | 0 | 0 | 0 |

Reading: no census family used Program Manager DDE in the part it reached (the 1996–1997 families that do — InstallShield 3,
Wise16, Setup Toolkit — are NE programs on the Win16 host, lane 6); the families that register (NSIS, Jazz 2) get their
Uninstall key, links and Start menu folders; one asked for a restart (Jazz 2); the IExpress packages probe `WININIT.INI`
(absent: `ERROR_FILE_NOT_FOUND`, as on a clean 98) and write `RunOnce`. The installer-style probe covers the
rest (WININIT.INI writing, SharedDLLs counting, RunOnceEx, the processed restart).

## Divergences fixed

1. **GetTempPath** (`sdk/win32/kernel32/dirs.c`, which also holds `GetWindowsDirectory/GetSystemDirectory` moved out of
   `files.c` so the test can fake the five calls it makes). Windows 95/98: TMP when it names an existing directory,
   else TEMP likewise, else the current directory. A variable absent from the process environment takes the default
   Windows 98 environment's value. A value without a trailing backslash gets one; a bare drive names that drive's
   current directory; a root is kept (`C:\`). The NT steps (USERPROFILE, Windows directory) and the no-existence check
   are gone. Test: `native_session_test.c` (production `start.c` environment and `dirs.c`; fails on the old code: a
   missing Temp used to be returned, USERPROFILE was consulted) and `test_shellreboot.py` (H1, production kernel32).
2. **RunOnceEx** (`apps/w32srv/restart.c`): sections below `HKLM\...\RunOnceEx` run in alphabetical order after the
   HKLM RunOnce entries and before the HKCU ones; `||command parameters` is the command, the single-bar DLL form is
   consumed and logged (`result=dll-entry-unsupported`), `Depend`, `Title`, `Flags` and the status dialog are not
   modelled; each value is deleted before it is handed out, durably, like RunOnce. Tests: `shell/shell_test.c runonceex`
   (order, deletion, replay after a service restart, Depend ignored) and `test_shellreboot.py` (a real
   probe's RunOnceEx entry executed by the production restart).

## Decisions needed (lead)

1. **WININIT.INI long names.** KB Q140570: "Destination and source files specified in Wininit.ini with long file names
   are ignored." CiukiOS honours them. Not changed: the QEMU restart probe (`src/probes/win32_restart/exercise.c`,
   names such as `f507d.source`) and `wininit()` in `shell_test.c` rely on it and real installers write short names
   (Inno and NSIS call `GetShortPathName`). Strictness would be a one-function change in `restart.c operand()`
   with those fixtures renamed to 8.3.
2. **A backslash in a Program Manager group name.** No Windows 95/98 source found for sub-folder creation; the current
   behaviour (`_`) is kept. If an InstallShield 3 family needs `Games\Name`, add it with the lane 6 evidence.
3. **GetTempPath in a session without its Temp directory.** The Windows 98 rule now returns the current directory
   (before: a path that does not exist). fx-hlis5 makes the session create `Local Settings\Temp` at logon, so the
   normal case is unchanged; the `no-temp` Half-Life case of `test_is5boot.py` (CD absent here, skipped) keeps its
   failure box either way.

## QEMU proposals (the lead runs them; the host twin is `test_shellreboot.py`)

- `acc-installer-restart` (`qemu-t23`): run the authored `shellaudit.exe` from the test disk as the first program of the
  session, then `ExitWindowsEx(EWX_REBOOT)` through the desktop's Restart item. Expect in the serial capture, in order:
  `[win32] restart begin`, `wininit line=1 op=delete`, `wininit line=2 op=rename`, `restart runonce queue=1`,
  `restart runonce queue=3` (RunOnceEx), `restart runonceex result=dll-entry-unsupported`, `restart complete handed=3`,
  and after the next logon `C:\WINDOWS\WININIT.BAK`, `C:\WINDOWS\TEMP\FINAL.DAT` present, `OLD.TMP`/`NEW.TMP` absent,
  the Uninstall entry listed in Add/Remove Programs with its `DisplayName`.
- `acc-installer-progman` (`qemu-t23`): an authored Win32 setup that sends `[CreateGroup(Ciuki Audit)][AddItem(...)]`
  to PROGMAN through DDEML and creates a link with `IShellLink`/`IPersistFile::Save`. Expect
  `[win32] progman op=CreateGroup group=Ciuki Audit`, `op=AddItem ... target=`, the folder and `.lnk` under
  `Start Menu\Programs`, and the group in the Programs menu. The census families that already do this on QEMU are
  Jazz Jackrabbit 2 (links) and NSIS.

## Not covered

- QEMU/hardware runs (not allowed here).
- A call trace of the 16-bit families (IS3, Wise16, ACME): NE programs, lane 6.
- The DLL entry form of `RunOnceEx` (needs an in-process DLL call).
- Families that wait on a wizard page within 60 s were measured to that page only (census limit, not a CiukiOS error).
