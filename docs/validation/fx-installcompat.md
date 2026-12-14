# fx-installcompat — process creation for installers: audit, general fixes, installer matrix

Directive: `docs/directives/fx-installcompat.md` (in git history) (owner, 2026-11-17: no per-title
microfixes; installers of any period game must work through general fixes).
Host evidence only; QEMU and hardware evidence remain with the lead.

## Sources

Microsoft Learn (checked 2026-11-17):

- [CreateProcessA](https://learn.microsoft.com/en-us/windows/win32/api/processthreadsapi/nf-processthreadsapi-createprocessa):
  search order for a module name without a path (directory the application
  loaded from, "the current directory for the parent process", 32-bit and
  16-bit system directories, Windows directory, PATH); `.exe` appended to a
  name without extension; a partial lpApplicationName is completed with the
  current drive and directory, without the search path; "The operating system
  may prepend a fully qualified path to an executable name that is provided
  without a fully qualified path."
- [GetModuleFileNameA](https://learn.microsoft.com/en-us/windows/win32/api/libloaderapi/nf-libloaderapi-getmodulefilenamea):
  "Retrieves the fully qualified path for the file that contains the specified module."
- [WinExec](https://learn.microsoft.com/en-us/windows/win32/api/winbase/nf-winbase-winexec):
  "The WinExec function returns when the started process calls the GetMessage
  function or a time-out limit is reached."
- [LoadModule](https://learn.microsoft.com/en-us/windows/win32/api/winbase/nf-winbase-loadmodule):
  "provided only for compatibility with 16-bit versions of Windows";
  LOADPARMS32 (environment, Pascal-style command tail, show block, reserved);
  same search order; success is a value greater than 31.
- [ShellExecuteA](https://learn.microsoft.com/en-us/windows/win32/api/shellapi/nf-shellapi-shellexecutea):
  lpDirectory is "the default (working) directory for the action"; "If a
  relative path is provided at lpFile, do not use a relative path for lpDirectory."

Wine 10.0 (upstream source, read 2026-11-17):

- [dlls/shell32/shlexec.c](https://gitlab.winehq.org/wine/wine/-/blob/wine-10.0/dlls/shell32/shlexec.c)
  `SHELL_FindExecutable(lpPath = lpDirectory, ...)`: a name with a directory
  part is `PathCombine(lpDirectory, lpFile)` checked with the program
  extensions, a bare name is resolved over {lpDirectory, current directory}
  (`PathResolveW`, `PathFindOnPathW`), the result is `GetFullPathName`d;
  `SHELL_ExecuteW`: "ShellExecute specifies the command from
  psei->lpDirectory if present. Not from the current dir as CreateProcess does".
- [dlls/shlwapi/path.c](https://gitlab.winehq.org/wine/wine/-/blob/wine-10.0/dlls/shlwapi/path.c)
  `PathFileExistsDefExtW`: extension order `.pif .com .exe .bat .lnk .cmd`.
- [dlls/kernel32/process.c](https://gitlab.winehq.org/wine/wine/-/blob/wine-10.0/dlls/kernel32/process.c)
  `WinExec`, `LoadModule`, `wait_input_idle` (USER's `WaitForInputIdle`, 30 s,
  only when user32 is loaded); LoadModule searches with `.exe`, then the name
  as given, and builds "name tail".
- [dlls/krnl386.exe16/ne_module.c](https://gitlab.winehq.org/wine/wine/-/blob/wine-10.0/dlls/krnl386.exe16/ne_module.c)
  `WinExec16`: the 16-bit name is resolved with `SearchPathA(NULL, name, ".exe")`
  to a full path before `LoadModule16`; a 32-bit module is handed on.
- Wine 10.0 `krnl386.exe16.spec`, `user.exe16.spec`, `gdi.exe16.spec`,
  `keyboard.drv16.spec`: ordinal names used below.

Existing project records: `docs/design/installshield5-bootstrap.md`,
`docs/design/win16-subsystem-contract.md` (§ installer substitution, Worms and
IS3 gates), `docs/validation/f5-15a2-installers.md`, `f5-15b-installers.md`,
`f5-15c-installers-tier.md`, `fx-hlautorun.md`, `fx-is5hl.md`.

This is Windows 95/98/XP Win32 process creation and the Win16 KERNEL loader;
NT's NTVDM is not involved anywhere below.

## Part 1a — process creation audit

| Path | Windows | CiukiOS before | Verdict / fix |
| --- | --- | --- | --- |
| Kernel CreateProcess search (`src/kernel/proc/win32/process.c executable`) | app dir, parent cwd, SYSTEM, WINDOWS, PATH; `.exe` appended when no extension | same order and rule | conforms |
| Name of the found image | fully qualified (CreateProcess may prepend the path; GetModuleFileName is fully qualified) | the searched spelling, relative when found in the parent's cwd (`install.exe`) | **defect class, fixed once**: `qualified_image()` names it by its full drive path in the parent's context |
| Child's uses of that name | — | PEB ImagePathName, GetModuleFileName, `w32_source_name` (the child's own "directory from which the application loaded"), IS5 sibling probes (`is5boot.h`), the Win16 host's application directory, all resolved in the **child's** cwd, which lpCurrentDirectory changes | all fixed by the one change above |
| lpCurrentDirectory | the child's cwd only; not part of the search | same | conforms |
| lpApplicationName partial | current drive/dir, no search, extension required | searched and `.exe` appended (more permissive) | kept: no title depends on the refusal |
| Unquoted long path with spaces | retries growing tokens | kernel32 retries on 2/3 | conforms |
| WinExec | returns after the child's input idle or a timeout | returned at once | **fixed**: 30 s USER WaitForInputIdle when user32 is loaded (Wine `wait_input_idle`) |
| LoadModule (Win32) | exported | **missing export**: any image importing it was refused at load | **implemented** (Wine LoadModule semantics, quoted module name) |
| ShellExecute(Ex) / FindExecutable relative lpFile + lpDirectory | lpFile found in lpDirectory first, fully qualified | CreateProcess got the bare name and searched the caller's directories; FindExecutable ignored lpDirectory | **fixed** in one helper `directory_file()` used by both |
| ShellExecute App Paths | fallback | fallback after ordinary search | conforms (unchanged) |
| Win16 KERNEL.WinExec / LoadModule of a PE | file found by the 16-bit search is started | the typed name was passed to CreateProcess, which searched again in the Win32 order from the host's directories | **fixed**: the resolved full path, quoted |
| Win16 KERNEL.WinExec of a NE | same Win16 group | same group (`w16_host_task`) | conforms |
| Win16 search order | Windows 3.x is commonly documented with the current directory first; no primary source re-read here | task dir first, then cwd (`find_image`) | recorded, not changed (shared with DLL loading; no failing case; verify against the Windows 3.1 SDK before changing) |
| Win16 search order (fx-is5win16) | Windows 3.1 Programmer's Reference Vol. 2: current dir, Windows, system, task dir, PATH | — | **fixed** in `w16_search` (search.c) for LoadLibrary/LoadModule/WinExec and OpenFile |
| DOS program (plain MZ, .COM, .BAT, .PIF) from Win32 CreateProcess/WinExec/ShellExecute, `command.com /c` | runs in a DOS VM (Windows 98 WINOLDAP) | refused with 193 (`w32_win16_classify` → PE validator) | gap 1, **closed by fx-dosfromwin** (`docs/validation/fx-dosfromwin.md`: the DOS agent) |
| DOS program from Win16 WinExec | DOS VM | error 11 | closed by fx-dosfromwin |
| 8.3 aliases of Joliet CD names | CDFS generates them | `iso9660.c` has no alias generation | open gap (unverified on media) |

## Part 1b — installer technology matrix (1995–2005)

"Real" = the original engine runs on CiukiOS APIs; "substitution" = CiukiOS code
replaces the vendor component; evidence ids refer to `tests/suites/*.json`.

| Family | Today | Evidence | Gap |
| --- | --- | --- | --- |
| InstallShield 3 (16-bit engine) | unsupported (no fixture) | win16 contract §11, O1 | lawful IS3 media; Win16 engine run |
| InstallShield 5.x NE stub + `_INST32I.EX_` | substitution of the stub (`is5boot`), real 32-bit engine | `acc-installshield5`; Half-Life original disc in H1 (fx-hlrun); `test_is5boot.py` | Part 1c |
| InstallShield 5.x PE SETUP.EXE | real, install not completed | `win32-installer-heroes3-demo-qemu-t23` (pending) | calibration |
| InstallShield 5.5/6/7 (IKernel.exe, DCOM, ISScript) | unsupported | no fixture; out-of-process COM out of scope (win32-layer research) | local-server COM |
| InstallShield Express | unknown | none | fixture |
| Wise 32-bit | real, install not completed | `win32-installer-half-life-uplink-qemu-t23` (pending) | calibration |
| Wise 16-bit | unknown (would take the Win16 host) | none | fixture |
| MindVision VISE | real, files copied, end-of-install hang open | `test_quake3.py`, `acc-quake3` | finish hang |
| Inno Setup | unknown | none | authored fixture (open source, like NSIS) |
| NSIS 2.x | real, verified | `w32-installer-nsis-qemu-t23`, `acc-uninstall-win32` | NSIS 3 |
| Windows Installer 1.x/2.0 | refused by name (`w32_refuse_image_name`, shell `refused`) | fx-msi round 1 partial, unmerged | fx-msi |
| Microsoft ACME | unknown | Win16 MS-Setup-style authored fixture only | fixture |
| IExpress / advpack / setupapi INF | real (Wine DLLs) | `chain.inf`, `inf_callback_test.c`; `win32-installer-aoe-trial-qemu-t23` (pending) | calibration |
| Setup Factory, Ghost Installer | unknown | none | fixtures |
| Self-extracting CAB / WinZip SE / PKSFX | CAB real (authored); WinZip SE real, not completed; Win16 PKSFX unknown | `selfextract.c`; UT/RCT pending | calibration |
| DirectX DXSETUP / DSETUP | substitution (reports 4.07.00.0716 installed) | `sdk/win32/ldr/installer.c`, `upper/dsetup.c` | DirectXDeviceDriverSetupA |
| Autorun launchers (MFC, Blizzard) | real | fx-hlautorun, Diablo/StarCraft pending | calibration |
| Autorun VB5/VB6, Director projectors | unknown | none | fixtures |
| DOS installers started from Windows | refused (193) before fx-dosfromwin; now the DOS agent | Part 1a, `fx-dosfromwin.md` | QEMU case `acc-installer-dos-from-win32` |

## Part 1c — decision: IS5 16-bit stubs stay on `is5boot` for now

Superseded by fx-is5win16 (2026-11-17, `docs/validation/fx-is5win16.md`): the
closure below is closed, original stubs reach the engine hand-off in a
host trace, and the Win16 host is the primary path with `is5boot` as the
logged fallback. The record of the earlier decision follows unchanged.

Static import closure of the owner's Worms Armageddon IS5 stub and its
`_SETUP.DLL` (read in place under `legacy/local/`, metadata only) against this
tree's Win16 export table (`scripts/win16/closure.py close()`): both images are
admitted NE (`load_policy ok`), 166 static demands, **23 unresolved**:
KERNEL FatalExit (1), LockSegment (23), UnlockSegment (24), SetErrorMode (107),
GetDOSEnvironment (131), FatalAppExit (137), GetFreeSpace (169), _hread (349);
USER DrawText (85), IsDialogMessage (90), RegisterWindowMessage (118),
EqualRect (244), SelectPalette (282), RealizePalette (283),
GetWindowPlacement (370), SubtractRect (373), AnsiUpper (431), AnsiNext (472),
AnsiPrev (473); GDI UnrealizeObject (150), ExtTextOut (351),
GetSystemPaletteEntries (375); KEYBOARD OemToAnsi (6). No dynamic trace exists.

Decision: the Win16 environment cannot run the original IS5 stub today, so the
kernel keeps `is5boot` as the admitted path. This does not satisfy the
contract's original-execution gate and is recorded as such. Switch criterion:
the closure above is closed, a dynamic trace closes too (`closure.py --original`
with `--trace`), and a QEMU case runs the original stub on the Win16 host to
the engine's first dialog; then `is5_redirect` moves behind Win16 admission
(Win16 first, `is5boot` only when the Win16 host is missing or refuses the
image, with a named record), in one change.

## Part 2 — general fixes and their regression tests

All tests below fail on the previous code (each was run against the old file).

1. Kernel CreateProcess names the found image fully qualified
   (`src/kernel/proc/win32/process.c qualified_image`). Drive-qualified, UNC and
   native (`/System/...`) names stay verbatim; a name the path service cannot
   complete keeps its searched spelling. Test:
   `tests/host/win32/kernel_core_test.c` "fx-installcompat CreateProcess"
   (`tests.host.win32.test_kernel_core`).
2. Win16 WinExec/LoadModule of a Win32 image starts the file the 16-bit search
   found (`sdk/win16/host/run.c load_command`). Test:
   `tests/host/win16/host_execution_test.c` (`tests.host.win16.test_execution`
   `test_production_dispatcher`).
3. ShellExecute(Ex)/FindExecutable resolve a relative lpFile in lpDirectory
   (`sdk/win32/shell/execute.c directory_file`; program extensions `.com .exe
   .bat`, the subset of Wine's order the shell can start). Tests:
   `tests/host/win32/installers/shell_test.c execute_directory`,
   `expected.json` spawns, `hlfix_test.c` (bare name found in the install
   folder; App Paths from a folder without it).
4. kernel32 `WinExec` waits for input idle (30 s, USER) and `LoadModule` is
   exported (`sdk/win32/kernel32/process.c`). Test:
   `tests/host/win32/console_test.c launch_tests` (`tests.host.win32.test_console`).
5. IS5 helper entry: regression for c2ef91ee4 (bare stub name) and the broken
   link of `is5boot_runtime_test.c` (the HEAD commit called GetFullPathNameA,
   which the service model lacked). Test: `test_is5boot.py`
   `test_production_helper_on_service_model`.

## QEMU acceptance proposals (fixtures authored, originals local-only)

- `acc-installer-relative-child`: authored PE launcher on the CD image that
  enters a subfolder (lpCurrentDirectory) and starts a bare-named authored
  child; the child writes `GetModuleFileNameA` and its cwd to a log. Expect a
  fully qualified module name.
- `acc-installer-shellexec-dir`: authored autorun calling
  `ShellExecute(0,"open","setup.exe",0,"<CD>\\SUB",1)` and WinExec of a GUI
  child, recording the child path and that WinExec returned after the
  child's first GetMessage.
- `acc-installer-win16-winexec-pe`: authored Win16 setup (Open Watcom, as
  `tests/host/win16/apps/setup16.c`) that WinExecs an authored PE from TEMP by
  short name.
- One case per family with an authored engine where the engine is free to
  build: Inno Setup, NSIS 3, IExpress (existing INF chain), CAB SFX; one
  local-only case per original-media family (IS5 Worms, Heroes3, Wise
  Uplink, VISE Q3, AoE IExpress, WinZip UT/RCT, Blizzard) via the existing
  pending `f5-installers.json` cases.
- After gap 1: `acc-installer-dos-from-win32` (authored Win32 launcher
  running an authored DOS `.EXE` and a `.BAT`, waiting on the process handle).
