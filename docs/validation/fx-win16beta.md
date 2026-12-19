# fx-win16beta — Win16 programs and 16-bit setups for the 1.0 Beta

Directive: `docs/directives/fx-win16beta.md` (owner decision 2026-12-19 15:15: Win16 enters the 1.0 Beta ISO).
Date of this record: 2026-12-19 (clock checked before writing). Host evidence only; the QEMU cases below are for
the lead, on the integrated image.

## Sources

- Windows 98 SE binaries of the owner's media (KRNL386.EXE, USER.EXE, GDI.EXE, SHELL.DLL, COMM.DRV), disassembled
  locally for the behaviour Wine does not implement; each place says so in its comment. Never redistributed.
- Windows 3.1 install of the owner's media (`third_party/windows31/installed`): the import-closure scan of its programs.
- Wine 10.0 16-bit modules, read only: `dlls/krnl386.exe16`, `user.exe16` (user.c, comm.c, message.c, window.c),
  `gdi.exe16`, `shell.dll16`, `mmsystem.dll16` (driver.c, mmio16.c), `olecli.dll16`, `olesvr.dll16`,
  `toolhelp.dll16`; `dlls/kernelbase/process.c` (create_vdm_process); `dlls/win32u/defwnd.c` (drag answers).
- Windows 3.1 SDK and DDK (installable drivers, DRV_* messages, comm API, DRAGINFO, SysErrorBox), Microsoft Learn
  (WinExec, CreateProcess, comm functions), Windows 98 Resource Kit (`build/rskt`, the VMM/KRNL386 model: one
  Win16 VM, cooperative tasks).

## Decisions

- **NE segment flag 2000h** is a 32-bit (USE32) segment for every module, without launch opt-in, as Windows 98's
  KRNL386 loads it: Windows 98 SE's own GDI.EXE (segments 32, 36, 37, 39, flags 3D10h/3C10h/3D50h) and DIBENG.DLL
  (nine segments) carry the bit on code that decodes only as 32-bit instructions, and Wine 10.0
  `krnl386.exe16/ne_segment.c` NE_CreateSegment gives such a segment a 32-bit descriptor
  (`sdk/win16/host/tasks.c:231`). This supersedes the contract's "keep `segment-32bit-unsupported`" row.
- **A Win16 launch from inside a Win16 group** (a PE program a 16-bit program started) starts a new group, as
  Wine's CreateProcessInternalW hands every Win16 image to `create_vdm_process`; WinExec between 16-bit tasks stays
  inside the host (`src/kernel/proc/win32/win16.c:352`, `personality.c:87`). Explorer, the Run box and any Win32
  program reach the same CreateProcess path.
- **Group or arena exhaustion** fails CreateProcess with 8 and shows Windows' "not enough memory" text instead of
  a silent failure (`personality.c:167`, `apps/desktop/client.c:8175`).
- **OLECLI and OLESVR are builtins** (`sdk/win16/ui/ole1.c`), because Write, Cardfile, Paintbrush, Sound Recorder
  and Packager import them and do not load without them.
- **COMM** (USER.200–215, 245) runs on the KERNEL32 comm calls with a notifier thread for WM_COMMNOTIFY
  (`sdk/win16/ui/comm16.c`), as Wine's user.exe16/comm.c does.

## Gap table

| # | Gap (before) | Where | Fix | Status |
| --- | --- | --- | --- | --- |
| 1 | Win16 launch by a member of a Win16 group refused (error 50, `win16-member-launch`) | HEAD `personality.c:117,139`, `win16.c:352` | new group per launch (Wine create_vdm_process) | closed |
| 2 | Group table/arena exhaustion: silent load failure | HEAD `personality.c:170` | error 8 + refusal dialog with Windows' wording | closed |
| 3 | NE 2000h segments refused | HEAD `tasks.c:193` | USE32 by default (Windows 98 KRNL386, Wine NE_CreateSegment) | closed |
| 4 | OLECLI/OLESVR missing: Write, Cardfile, Paintbrush, Sound Recorder, Packager do not load | HEAD `tasks.c:124` | builtins, 59 + 11 exports (`ole1.c`) | closed |
| 5 | COMM: only OpenComm/CloseComm | HEAD `inst16.c:561,724` | USER.200–215, 245 (`comm16.c`) | closed |
| 6 | KERNEL file functions not on the task's DOS session (current directory, search handles differ from _lopen's) | `win98api.c` | `ops.task_dos` (`tasks.c:120`) | closed |
| 7 | x87 emulator INT 3Ch (segment-override forms) refused | HEAD `run.c:2274` | patched as KRNL386 does (`run.c:2338`) | closed |
| 8 | Win98 SE 16-bit program imports unbound (CHARMAP, CLIPBRD, CLIPBOOK, FREECELL, MSHEARTS, SOL, SYSEDIT, WINFILE, DEFRAG, WINPOPUP, COMMCTRL/CARDS) | closure scan | `win98api.c`, `run.c` K rows 46, 323, 328, 360, registry KERNEL.216–227 (`shell.c`) | closed |
| 9 | Windows 3.1 program imports unbound (PROGMAN, WINFILE, WRITE, CARDFILE, PBRUSH, TERMINAL, SOUNDREC, CLOCK, CONTROL, MAIN.CPL, DRIVERS.CPL, setup) | closure scan | `win31api.c`, `runtime_kernel.c` 106/121/154/163/164/168 | closed |
| 10 | Installable drivers USER.250–257 absent (CONTROL.EXE, DRIVERS.CPL) | closure scan | Wine mmsystem.dll16 driver.c port + host DRIVERPROC loading (`run.c:1310`) | closed |
| 11 | DragObject USER.464 absent (WINFILE drag and drop) | closure scan | Wine DragObject16 port, direct 16-bit delivery (`win31api.c:298`) | closed |
| 12 | DefWindowProc16 declined WM_QUERYDROPOBJECT/WM_DROPOBJECT | `special.c` | Windows' answers (`win31api.c:229`) | closed |
| 13 | GDI.467 UnicodeToAnsi absent (MAIN.CPL) | closure scan | Windows 98 SE GDI.EXE behaviour (`win31api.c:554`) | closed |
| 14 | PE host link: 64-bit division (`__alldiv`) in `ole1.c` broke `win16host.exe` | `ole1.c:185` | exact 32-bit form | closed |
| 15 | Stale suite reason: f5-installers Worms Armageddon demo "deferred (Win16)" | `tests/suites/f5-installers.json` | reason updated (still pending: unpinned screens) | closed |
| 16 | TOOLHELP.67, 68, 71–77 (DRWATSON; PACKAGER uses 73/74) | closure scan | — | **open** |
| 17 | USER.606 FormatMessage (Windows 98 SE PROGMAN.EXE) | closure scan | Windows 98 SE USER.EXE ordinal 606 ported (`win98api.c` format_message) | closed |
| 18 | SHELL.400/401 (Windows 98 SE WINFILE, SCANDSKW, UNINSTAL) | closure scan | — | **open** |
| 19 | No QEMU case starts a Win16 program by double-click in Explorer | `tests/suites` | — | **open** (case to author) |

The closure scans after the fixes (Windows 3.1: 71 files; Windows 98 SE: 1510 files) leave, among applications,
only rows 16 and 18. The remaining hits are Windows system components replaced by builtins or out of scope (DDRAW16,
DCIMAN, SETUPX, DESKCP16, SYSDM.CPL, MSACM, PIFMGR, Win32s, the Mwave drivers).

## Deviations from Windows

- OLE 1.0: no DDE activation of a server application (an object is edited and rendered by the bridge); LeDoVerb
  (OLECLI.217) is an extra ordinal; the Static object stream layout is CiukiOS's; metafile presentations draw
  unscaled.
- COMM: CN_RECEIVE has no partial-queue timeout; CN_TRANSMIT is approximated through EV_TXEMPTY; XON/XOFF is refused
  by the driver ABI (error 50 from SetCommState); EV_PERR, EV_RX80FULL, EV_EVENT1/2 are never raised; GETBASEIRQ
  answers LOWORD base, HIWORD IRQ of the standard ports.
- KERNEL: LocalShrink answers the heap size and does not shrink; GlobalNotify is stored and never called (as Wine);
  SetSwapAreaSize answers the size asked (as Wine).
- SHELL.RegisterShellHook answers FALSE (USER32 has no WH_SHELL hook).
- mmioRename with a 16-bit I/O procedure answers MMSYSERR_ERROR (MMSYSTEM.1221 is not bridged).
- Installable drivers: the list is one per Win16 group (Windows 3.x has one per system) and holds 64 open
  instances (Windows' bound is USER's local heap); each CloseDriver frees its OpenDriver's module use (Wine never
  frees it); DefDriverProc refuses only hDriver 0 (Windows 98 SE also refuses a handle above USER's handle bound,
  which has no equivalent here).
- FormatMessage (USER.606): FORMAT_MESSAGE_FROM_SYSTEM reads USER.EXE's own string table, which the builtin USER does
  not carry, so such a message is not found (0, Windows' answer for an id its table lacks); a text longer than the
  work block fails (Windows writes past its block); the ALLOCATE_BUFFER block comes from the task's own DS heap
  (KERNEL.5 as bridged), so a caller running on another DS fails instead of allocating there.
- DragObject delivers the drag messages directly to 16-bit window procedures of the calling program; other windows
  answer as DefWindowProc does; the cursor shown before the drag is restored (Wine restores a cursor it never saved).

## Host evidence

See the lane report `build/codex/win16beta-report.md` (commands, exit codes). Unit tests:
`tests/host/win16/ui_win98api_test.c` (win98api, win31api: drivers, DragObject, UnicodeToAnsi), `ui_comm16_test.c`,
`ui_ole1_test.c`, `ui_runtime_binding_test.c`, `host_execution_test.c` (DRIVERPROC loading on the real NE loader),
`tests/host/win32/win16_kernel_test.c` and `kernel_core_test.c` (member launch, group exhaustion).

## QEMU cases for the lead (integrated image)

- `tests/suites/acc-t23.json`: `acc-win16-install` (a 16-bit setup from CD and the program it installs, started from
  Run), `acc-installshield5`.
- `tests/suites/acc-installers.json`: `acc-installer-is3` (InstallShield 3 16-bit), `acc-installer-is5-worms`
  (InstallShield 5 NE stub), `acc-installer-progman` (Program Manager DDE), `acc-installer-win16-winexec-pe`,
  `acc-installer-win16-winexec-bat`.
