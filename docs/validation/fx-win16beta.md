# fx-win16beta — Win16 programs and 16-bit setups for the 1.0 Beta

Directive: `docs/directives/fx-win16beta.md` (owner decision 2026-12-19 15:15: Win16 enters the 1.0 Beta ISO).
Date of this record: 2026-12-19 (clock checked before writing); round 2 added 2026-12-19 23:39. Host evidence only;
the QEMU cases below are for the lead, on the integrated image.

## Sources

- Windows 98 SE binaries of the owner's media (KRNL386.EXE, USER.EXE, GDI.EXE, SHELL.DLL, COMM.DRV, and the
  installed SHELL.DLL that BASE4.CAB carries as `shell.new`), disassembled locally to observe behaviour only, where
  Wine does not implement it: no code is translated from them (round 2, binding), each place says "observed" in its
  comment, and nothing is redistributed.
- Windows 3.1 TOOLHELP.DLL of the owner's media (`third_party/windows31/installed/SYSTEM`), disassembled locally to
  observe behaviour only (registration order, the interrupt frame's place, the low-stack threshold, the end of the
  chain, TerminateApp's two paths).
- TOOLHELP documentation: Windows 3.1 SDK TOOLHELP.H as Open Watcom 1.9 ships it (`h/win/toolhelp.h`); Microsoft,
  "Fault handling in Windows 3.1" (FAULT.EXE and HANDLER.ASM, 1992); Microsoft KB Q99671, Q125689, Q107173.
- Windows 3.1 install of the owner's media (`third_party/windows31/installed`): the import-closure scan of its programs.
- Wine 10.0 16-bit modules, read only: `dlls/krnl386.exe16`, `user.exe16` (user.c, comm.c, message.c, window.c),
  `gdi.exe16`, `shell.dll16`, `mmsystem.dll16` (driver.c, mmio16.c), `olecli.dll16`, `olesvr.dll16`,
  `toolhelp.dll16` (ordinals and argument words; its notification, interrupt and stack-trace calls are stubs),
  `user.exe16/user.c` FormatMessage16 (the base of USER.606); `dlls/kernelbase/process.c` (create_vdm_process); `dlls/win32u/defwnd.c` (drag answers).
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
- **TOOLHELP notifications, interrupts and TerminateApp** run in the host (`sdk/win16/host/toolhelp16.inc`), because
  their callbacks run on a task's own 16-bit frame: NotifyRegister callbacks get every NFY_* event the host raises in
  the event's task (KB Q125689), in registration order, and InterruptRegister callbacks get the CPU faults 0, 1, 3, 6,
  12, 13 and 14 with the Windows 3.1 frame; a fault nobody handles keeps its default action (the fault report).
- **SHELL.400/401** are not implemented in round 2 (gap 18): their signatures are established below, and the
  CiukiOS service each one should reach is a decision for the lead.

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
| 16 | TOOLHELP.67, 68, 71–77 (DRWATSON; PACKAGER uses 73/74) | closure scan | `toolhelp16.inc` (67 StackTraceCSIPFirst, 68 StackTraceNext, 71 SystemHeapInfo, 72 MemManInfo, 73/74 Notify(Un)Register, 75/76 Interrupt(Un)Register, 77 TerminateApp); events from `run.c` (task start/exit, module load/free, DLL start, task switch, RIP, OUTSTR, LOG*), faults from `run.c:2397,2404,2500` | closed (round 2) |
| 17 | USER.606 FormatMessage (Windows 98 SE PROGMAN.EXE) | closure scan | reworked in round 2 from Wine 10.0 FormatMessage16, inserts through the 16-bit wsprintf; Windows 98 SE behaviour recorded as observed facts, no code taken (`win98api.c:394`) | closed |
| 18 | SHELL.400/401 (Windows 98 SE WINFILE, SCANDSKW, UNINSTAL) | closure scan | signatures established (below); no implementation | **open** (decision for the lead) |
| 19 | No QEMU case starts a Win16 program from Explorer | `tests/suites` | `acc-t23.json` `acc-win16-install`, steps `explorer-*` (Run box, then Files) | closed (case written; QEMU run is the lead's) |
| 20 | Installable-driver list bounded at 64 instances | `win31api.c` | grows by doubling from the group heap up to the 65535-handle space; when it cannot grow, OpenDriver is NULL with `win16-driver-list-memory` (8) (`win31api.c:66,81`) | closed (round 2) |

The closure scans after the fixes (Windows 3.1: 71 files; Windows 98 SE: 1510 files) leave, among applications,
only row 18 (row 16 closed in round 2). The remaining hits are Windows system components replaced by builtins or out of scope (DDRAW16,
DCIMAN, SETUPX, DESKCP16, SYSDM.CPL, MSACM, PIFMGR, Win32s, the Mwave drivers).

### SHELL.400 and SHELL.401 (gap 18)

What was tried and found. The SHELL.DLL of the Windows 98 SE CD's PRECOPY cabinets (41791 bytes) is Windows 3.1's
SHELL 3.10 for Setup's mini-Windows: its highest ordinal is 128, so round 1 looked in the wrong file (and its NE
parser read 7-byte movable entries; they are 6). The installed SHELL.DLL is the BASE4.CAB file `shell.new`
(129347 bytes). Its entry table exports 400 SHFORMATDRIVE (segment 4, 2074h), 401 SHCHECKDRIVE (segment 5, 6352h)
and 402 _RUNDLLCHECKDRIVE. Its importers are WINFILE.EXE (SHELL 20, 22, 400), SCANDSKW.EXE (262, 401) and
UNINSTAL.EXE (401). Behaviour observed in its code (no code taken):

- **SHELL.400 `DWORD FAR PASCAL SHFormatDrive(HWND hwnd, UINT drive, UINT fmtID, UINT options)`**, `RETF 8`. The
  drive is 0 for A:. Bit 15 of the options is cleared. It runs its own modal format dialog (dialog resource 191h)
  and answers in DX:AX FFFFFFFFh (error), FFFFFFFEh (cancelled), FFFFFFFDh (the drive cannot be formatted), or the
  format ID. This is the 16-bit form of the documented 32-bit SHFormatDrive (Microsoft Learn, shlobj_core.h).
- **SHELL.401 `DWORD FAR PASCAL SHCheckDrive(HWND hwnd, DWORD options, DWORD driveMask, LPVOID FAR *result)`**,
  `RETF 0Eh` (14 bytes): hwnd at BP+12h, options at BP+0Eh, the drive bit mask (bit 0 = A:) at BP+0Ah, and a far
  pointer at BP+6 whose target it zeroes at entry. It is the ScanDisk for Windows user interface engine (about
  28 KB of code), and it answers 0, 1 or FFFFFFF9h..FFFFFFFFh. No public document describes it; Wine has no row
  for either ordinal.

Why it stays open. A faithful SHFormatDrive needs a format dialog that can be started from outside Files with a
result. Files' Format dialog (`files_disk_open(a,drive,1)`) has no external entry point. A faithful SHCheckDrive
needs the native ScanDisk (`/Programs/scandisk`, `ciuki_scandisk()`) to report a result its caller can map;
ScanDisk's exit code carries none. Both need a decision on an interface outside this lane (Files, ScanDisk), so
they are reported to the lead (`build/codex/win16beta-report.md`, Round 2) instead of being answered with a stub.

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
- Installable drivers: the list is one per Win16 group (Windows 3.x has one per system). It has no fixed bound
  (round 2): it grows from the group's heap up to 65535 instances (the 16-bit handle space), and when it cannot grow
  OpenDriver answers NULL with `win16-driver-list-memory` (8). Windows' bound is USER's local heap, so the point
  where Windows refuses differs. Each CloseDriver frees its OpenDriver's module use (Wine never frees it).
  DefDriverProc refuses only hDriver 0. Windows 98 SE also refuses a handle above USER's handle bound, which has no
  equivalent here.
- FormatMessage (USER.606, reworked from Wine in round 2): FORMAT_MESSAGE_FROM_SYSTEM reads USER.EXE's own string
  table, which the builtin USER does not carry, so such a message is not found (0, Windows' answer for an id its
  table lacks; Wine invents a "Systemmessage" text). A tab moves the column to the next multiple of 8. An insert
  that wsprintf cannot print, or whose text exceeds wsprintf's 1024-byte buffer, answers 0. The ALLOCATE_BUFFER block
  comes from the task's own DS heap (LocalAlloc as bridged).
- TOOLHELP (round 2):
  - Scope is one Win16 group. A callback sees the events and faults of its own group's tasks; the other Win16
    groups and the Win32 processes are invisible to it. Windows 3.x/9x have one Win16 VM, so Windows shows every
    Win16 task.
  - NotifyRegister and InterruptRegister refuse a task handle that is not a live task of the group, and a callback
    that is not a code selector. Windows 3.1 TOOLHELP accepts both and faults later.
  - NFY_TASKOUT runs just before NFY_TASKIN on the incoming task's native thread and 16-bit stack, with the
    outgoing task made current (GetCurrentTask answers it). Windows runs it on the outgoing task's own stack.
  - NFY_INCHAR is never raised (there is no debug terminal input). The loader places every segment when the module
    loads, so NFY_LOADSEG is raised for all of a module's segments before its first code runs, plus one for each
    further instance's DGROUP. NFY_FREESEG is raised for each segment when the module is freed. Windows raises
    LOADSEG and FREESEG at each demand load and discard.
  - A bridge parameter refusal raises no NFY_LOGPARAMERROR; only KERNEL.325 LogParamError calls do.
  - SystemHeapInfo answers USER32's free-resource percentages. Its segment handles are 0: the builtin USER and GDI
    have no 16-bit heap segments.
  - Each callback of a fault chain starts with the fault's registers. Windows passes on the registers the previous
    callback left.
  - A task keeps at most 4 nested fault records. A fifth nested fault reuses the oldest record.
  - TerminateApp(UAE_BOX) shows the error box through the group's Win16 fault report (W32_REPORT_WIN16_FAULT).
    The kernel takes one such report per host process and records the host's later exit as a crash
    (`src/kernel/proc/win32/diagnostics.c:2103`). The group's other tasks keep running, but a second UAE in the same
    group shows no second box.
  - TerminateApp of another task marks it and wakes it. The task ends when it next runs, not through an immediate
    task switch. A terminated task blocked in a native modal loop that never calls back into 16-bit code ends only
    when that loop returns.
- DragObject delivers the drag messages directly to 16-bit window procedures of the calling program; other windows
  answer as DefWindowProc does; the cursor shown before the drag is restored (Wine restores a cursor it never saved).

## Host evidence

See the lane report `build/codex/win16beta-report.md` (commands, exit codes). Unit tests:
`tests/host/win16/ui_win98api_test.c` (win98api, win31api: drivers including the grown list and the refusal,
FormatMessage, DragObject, UnicodeToAnsi), `ui_comm16_test.c`, `ui_ole1_test.c`, `ui_runtime_binding_test.c`,
`host_execution_test.c` (DRIVERPROC loading on the real NE loader; round 2: `toolhelp_review` covers registration
rules, chain order, LOG records, TASKOUT/TASKIN, TerminateApp, nested notifications, RIP, the interrupt frame, RETF
chain, IRET restart, the low-stack frame, stack traces, SystemHeapInfo and MemManInfo; a whole-run registration
checks STARTTASK, LOADSEG, STARTDLL, EXITTASK, DELMODULE and FREESEG; cycles 107/108 check the default action of a
fault passed on and of a busy TOOLHELP stack),
`tests/host/win32/win16_kernel_test.c` and `kernel_core_test.c` (member launch, group exhaustion).

## QEMU cases for the lead (integrated image)

- `tests/suites/acc-t23.json`: `acc-win16-install` (a 16-bit setup from CD and the program it installs, started from
  Run; round 2 adds the Explorer steps `explorer-run-open` … `explorer-app-exit`: the Run box starts
  `files --select=/CIUKI/NOTEPAD16.EXE`, Enter in Files opens the selected Win16 program, its window gets focus and
  Alt+F4 ends it with a clean host exit; assertions `explorer-app-host-exit` and `explorer-app-named`; written
  without QEMU, the lead calibrates the waits), `acc-installshield5`.
- `tests/suites/acc-installers.json`: `acc-installer-is3` (InstallShield 3 16-bit), `acc-installer-is5-worms`
  (InstallShield 5 NE stub), `acc-installer-progman` (Program Manager DDE), `acc-installer-win16-winexec-pe`,
  `acc-installer-win16-winexec-bat`.
