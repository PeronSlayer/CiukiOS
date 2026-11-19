# fx-inst-win16 — 16-bit installer families on the Win16 host

Directive: `docs/directives/fx-inst-win16.md` (fx-instcensus lane 6). Host evidence only (the Win16 host's portable
fixture, `tests/host/win16`); QEMU `acc-installer-is3`, the kernel path and the trial machine stay with the lead. This
is the Windows 3.x / 9x Win16 subsystem (KRNL386 and USER semantics inside one Win16 group); Windows NT's NTVDM/WOW is
not involved.

## Result per sample

Each run is the production Win16 host (`sdk/win16/host`, `rt`, `ui`, `ne`) on the unmodified original, read in place
as the CD-ROM `D:`, driven by the operator's Enter (the H1 "defaults" action) until the installer's own last dialog.
Instruction counts are guest 16-bit instructions on the test CPU.

| Family | Sample (local, receipt beside it) | Result on the host | Instructions |
| --- | --- | --- | --- |
| Wise 16-bit | `wise16-letris` (Letris, 1998 shareware) | **completes**: "Installation Complete!", the game files in `C:\program_\xtreme\Letris`, `INSTALL.LOG` | 68 M |
| Wise 16-bit | `wise16-opera` (Opera 3.10 for Windows 3.1) | **completes**: "Opera has been successfully installed"; ends with `PostMessage(HWND_BROADCAST, WM_WININICHANGE)` | 420 M |
| Wise 16-bit | `wise16-popdemo` (1998 game demo) | **completes**: "Installation Completed!", game files, `Jester.ttf` + `Jester.FOT`, shared `MSVCRT.DLL`, Start menu group `Pop!`, `WIN.INI` | 811 M |
| MS Setup Toolkit | `mssetup-wing` (WinG SDK 1.0, `WING10.EXE` ZIP/PKLITE SFX, `SETUP.EXE` + `_MSSETUP`, `MSCOMSTF/MSUILSTF/MSINSSTF/MSSHLSTF.DLL`, `WING.MST`) | **completes**: "Setup Succeeded!", the whole `C:\WING` tree (LZ-expanded), `C:\WINDOWS\SYSTEM\WING*.DLL`, Program Manager group `WinG SDK` with its items through DDE | 37 M |
| InstallShield 3 | `ar30-16` (`AR16E30.EXE`, Acrobat Reader 3.0 16-bit) | the original four-task chain runs: the self-extractor expands the 3.2 MB archive, starts `SETUP.EXE -sms`, which starts the engine (`_INS0433._MP`, module `ISSET_SE`) and `_ISDEL.EXE`. On the Windows 98 identity the engine reaches **the product's own gate**, which refuses Windows 95/98 ("requires Windows 3.1x - 16 bit, and you are running Windows 95"): the real behaviour of this installer on Windows 9x, not a host defect; the extractor then removes its files (178 M instructions). With the fixture answering Windows 3.11 to `GetVersion` (`CIUKI_APP16_GETVERSION=0b03`) the same chain **installs to the end**: "Setup is Complete!", `C:\Acrobat3\Read16` (the whole tree), `ACROREAD.INI`, `UNINST16.EXE`, Program Manager group `Adobe Acrobat` with 2 items (Start menu), the extractor sees the engine gone and every task ends (1.42 G instructions, `faults=0`). **Not a completed install on a Windows 98 identity: the product refuses it** | 178 M (gate), 1.42 G (3.11) |
| InstallShield 3 | `is3-tiptap` (TipTap Lite 2.2.1, PolyVision 1996 shareware, two data disks) | `-s -f1D:\setup.iss`: **completes**, 4 tasks (launcher, engine, `_ISDEL.EXE`, the engine's decompression server `_INZ0433._MP`): 5 TrueType fonts with `.FOT` and `WIN.INI [Fonts]`, `DVA.386` in `SYSTEM.INI`, `TT211K8.DLL` (768000 bytes, continued on `_SETUP.2`), private INI, Start menu group `PolyVision Software` with 6 items, `ResultCode=0`; the script ends with `ExitWindows(EW_REBOOTSYSTEM)`, accepted, session ends, temporary files left to `WININIT.INI` | 612 M |

Static closure (`scripts/win16/closure.py`) of every launcher and extracted engine NE: no missing import. Dynamic
closure: every `module.ordinal` any run called is in the implemented export set (`closure.exports()`).

## Sources

Wine 10.0 (tag `wine-10.0`, https://github.com/wine-mirror/wine/tree/wine-10.0), files read in this session:

| Behaviour | Wine file and function |
| --- | --- |
| self-loading NE: `BootApp`, `LoadAppSeg` | `dlls/krnl386.exe16/ne_segment.c` `NE_LoadAllSegments`, `NE_LoadSegment` (`WOWCallback16Ex(BootApp/LoadAppSeg, WCB16_PASCAL, ...)`, `hSeg = LOWORD(ret)`) |
| OSFIXUP relocations ignored, hardware FPU used | `ne_segment.c` relocation loop, `NE_RELTYPE_OSFIXUP`: "Let's just ignore them and try to use the hardware floating point" |
| `MyAlloc` (KERNEL.668), `PatchCodeHandle` (110) | `ne_segment.c` `MyAlloc16`, `PatchCodeHandle16` |
| `EntryAddrProc` (667) | `dlls/krnl386.exe16/ne_module.c` `EntryAddrProc16` (`NE_GetEntryPointEx`, `CURRENT_STACK16->ecx = hModule`) |
| `GetModuleHandle` by module name, then by file base name | `ne_module.c` `GetModuleHandle16` (three passes: exact name, upper-cased name, base file name) |
| `FarSetOwner` (403), `FarGetOwner` (404) | `dlls/krnl386.exe16/global.c` |
| `FreeProcInstance` ignores a pointer that is not a live thunk | `dlls/krnl386.exe16/task.c` `FreeProcInstance16` -> `TASK_FreeThunk` (returns FALSE when the selector is in no thunk segment) |
| local heap grows with its segment | `dlls/krnl386.exe16/local.c` `LOCAL_GrowHeap` (`GlobalReAlloc16` to 64 KiB) |
| WIN87EM `_fpMath` and the 3 stubs | `dlls/win87em.dll16/win87em.c`, `win87em.dll16.spec` (1 register `_fpMath`; 3-5 `__WinEm87Info/Restore/Save`) |
| DDEML, 26 exports | `dlls/ddeml.dll16/ddeml.c`, `ddeml.dll16.spec` (`DdeInitialize` 2 with a thunk per instance) |
| hooks | `dlls/user.exe16/hook.c` (whole file) and `user.exe16.spec` 121, 123, 234, 235, 291-293; structures `include/wine/winuser16.h` |
| `LoadAccelerators16` | `dlls/user.exe16/user.c` (`count = size / sizeof(ACCEL16)`, `fVirt & 0x7f`) |
| other USER/GDI exports | `dlls/user.exe16/{user,window,dialog,comm}.c`, `dlls/gdi.exe16/gdi.c` (file per function listed in `sdk/win16/ui/inst16.c`); `tests.host.win16.test_ui.test_export_ordinals_match_wine` compares every added `(module, ordinal, name)` with the Wine spec files, now including `DDEML` |
| class lookup for 16-bit instances | `dlls/user.exe16/window.c` `RegisterClassEx16` (`GetExePtr`), `server/class.c` `find_class` |

Microsoft Windows 3.1 SDK behaviour used from the Win16 documentation, not re-read this session: `ACCEL` (fVirt 80h
marks the last entry), `GetVersion`, `RegisterClass`/`CS_GLOBALCLASS`. The InstallShield 3 switches (`-s -f1<file>`,
`-sms`) are taken from the command lines the originals themselves use (`SETUP.EXE -sms` from the self-extractor,
`-s` with a `setup.iss` response file for TipTap), not from documentation.

## Decisions and deviations

- **OSFIXUP (contract D-F9).** `NE_POLICY_OSFIXUP` / `W16_LDR_ALLOW_OSFIXUP` (new): the host records and ignores the
  floating-point-emulator fixups of Microsoft C `-f`, as Wine does, and the existing INT 34h-3Dh patch-on-first-use
  (run.c, 3Ch/3Eh refused by name) supplies the native forms. The InstallShield 3 engine (`_INST16`) has them.
  Policy 0 keeps the named refusal (`test_native_build` negative control "x87: rejected").
- **Hooks.** One hook per type and task, as Wine. `WH_CALLWNDPROC` reaches the Win16 procedure only for the scalar
  messages of the bridge's own packing (Wine routes every message through its window-procedure thunks).
  `WH_CBT` HCBT_CREATEWND builds `CBT_CREATEWND16`/`CREATESTRUCT16` in guest memory with the class and caption
  copied; the hwnd arguments are the bridge's 16-bit handles, not Wine's truncated 32-bit ones.
- **Window classes of libraries.** A class registered by a library, or with `CS_GLOBALCLASS`, is registered with
  instance 0 (global in the native class table). `MSUILSTF.DLL` registers `PRO` and `stext` without
  `CS_GLOBALCLASS` and `MSINSSTF.DLL` creates dialogs of them with its own instance; Windows 3.1/95 accept that, Wine's
  `find_class` would not. Applications keep per-instance classes.
- **GetModuleHandle** also matches the base file name (Wine); InstallShield 3 asks `GetModuleHandle("ADOBERSC.DLL")`
  after `LoadLibrary` and unloads the library when the answer is 0.
- **FreeProcInstance** of a non-thunk or freed thunk is a no-op (Wine); a window procedure whose thunk was freed while
  its window lived (InstallShield 3 frees its dialog procedures, then broadcasts a registered message) is declined at
  the callback: the sender gets 0 instead of the INT 3 fault that ended the group.
- **`LoadAccelerators`** builds the table up to the entry with fVirt bit 80h (Windows 3.1) instead of `size / 5`
  entries (Wine): `_INST16` has a 512-byte, 4-entry table.
- **`PostMessage(WM_WININICHANGE)`** with a null lParam is allowed (a posted pointer message with data is still
  refused as synchronous-only).
- **`GetAspectRatioFilter`** (GDI.353) returns the `GetAspectRatioFilterEx` value; Wine has `stub`.
- **ExitWindows ends the session (fx-inst-win16, run 2).** Windows 3.1 SDK `ExitWindows`: returns only when an application
  refused (`WM_QUERYENDSESSION`); an accepted request never returns. InstallShield 3 ends with
  `ExitWindows(EW_REBOOTSYSTEM)` (`SdFinishReboot`, `BootOption=3` of the response file) and takes a return as a failed
  restart: it wrote `ResultCode=-1`, ran `UNINST16 -a` and rolled the whole installation back. The Win16 host now ends
  the calling task when `ExitWindows`/`ExitWindowsExec` is accepted and every other task at its next system call
  (`session_end`, `run.c`). On the image the request lands in `W32R_SHUTDOWN_REQUEST` (f5-07B): the desktop's virtual
  restart of the personality with `RunOnce`/`WININIT.INI`, as for a Win32 installer. `EW_REBOOTSYSTEM` (0x43) maps to
  `EWX_REBOOT`; `EW_RESTARTWINDOWS` (0x42) and 0 keep Wine 10.0 `user.exe16/user.c` `ExitWindows16`
  (`ExitWindowsEx(EWX_LOGOFF, 0xffffffff)`, file read this session). The end-session notification
  (`WM_QUERYENDSESSION`/`WM_ENDSESSION`) to the windows of the Win16 group rides on the desktop's session mechanism
  and is not added by the host.
- **Task-owned protected-mode vectors.** INT 00h/02h/04h/06h/07h/3Eh/75h belong to the task (TDB 26h-4Ah); every other vector
  is global. A shared table made the second task restore the first task's stale selector at exit (`run.c`
  `vector_slot`; wine-devel 2003-10 "Protected mode interrupt problem"; Pietrek, *Windows Internals*, TDB).
- **WinExec/LoadModule lets the started task run first** (one yield): the InstallShield 3 engine starts its decompression
  server and enumerates windows at once for the server's.
- **DC and GDI-object guest indices are reused after release** (`ReleaseDC`, `DeleteDC`, `DeleteObject`; Wine 10.0 gdi.exe16
  keeps a free list); window, menu and instance handles keep the no-reuse rule. A progress bar takes a DC and four
  objects per update.
- **Fixture, not product:** several tasks run as fibers (native threads holding one baton, `app16_fiber.c`; the kernel
  model has five USER threads, `kernel_bridge.c`); `MessageBox` answers its default button (Yes/Retry/Abort first button);
  gdi32 releases its objects and font faces at the end (`w32_gdi_process_exit`, the FreeLibrary detach); the harness
  profile files `C:\WINDOWS\SYSTEM.INI` and `WIN.INI` exist as on every Windows 98 installation; fonts a program installs go to
  a scratch folder of the build.
- **Registration database** (`SHELL` REG.DAT API) tested through a small in-memory tree
  (`tests/host/win16/app16_registry.c`); on the image the real advapi32 registry answers.
- **Program Manager `AddItem`** keeps the server rule (the program must exist, `apps/w32srv/progman.c`); the fixture
  disk has a stand-in `C:\WINDOWS\WINHELP.EXE`, the Windows 98 base file the Setup Toolkit's `winhelp` item names.

- **Windows of an ended task (fixture; run 3).** When a Win16 task ends its thread ends and USER destroys the windows of that
  thread (Wine 10.0 `server/thread.c` `kill_thread` -> `destroy_thread_windows`, `server/window.c`; production: kernel32
  `ExitThread` -> `w32_user_thread_exit`, `sdk/win32/user32/runtime.c`). The harness's fibers are no kernel threads, so
  `fiber_main` calls `w32_user_thread_exit()` when a task ends. Without it the windows of the ended `_ISDEL.EXE` stayed in the
  window table and the `SendMessage(HWND_BROADCAST, 0xC00A)` of `SETUP.EXE` (`SendMessageA` of `user32/messages.c` walks every
  top-level window) waited forever for a receiver that no longer existed: the self-extractor polled `GetModuleHandle("ISSET_SE")`
  to the instruction budget (the former gap 2).
- **Message calls on a destroyed window (`ui/messages.c` `prepare`).** `SendMessage`, `DefWindowProc`, `DispatchMessage`,
  `CallWindowProc` expand the window as any 16-bit HWND and let USER32 fail a handle that names no window (Wine 10.0
  `dlls/user.exe16/message.c` `DefWindowProc16` -> `WINPROC_CallProc16To32A` with the raw 16-bit handle; `window.c`
  `WIN_Handle32`), instead of failing the bridge and killing the group (`win16-handle-type-or-lifetime`). The self-extractor's
  progress window procedure handles `WM_TIMER` by `DestroyWindow` of its own window and then falls through to `DefWindowProc` on
  the handle just destroyed. A forgotten handle becomes `0x80000000|handle`, never NULL (a NULL hwnd would turn a post into a
  thread message).
- **Fixture trace record.** The call record (`calls_of`: the dynamic closure evidence) was a 1 MiB buffer that a 1.4 million
  call run filled with its first calls, so the last ones (`ExitWindows`, the end of a chain) were missing. Past three quarters
  of the buffer only a call not recorded yet is added.
- **Fixture launch of a PE.** The fixture does not run a Win32 image a 16-bit task starts (`APP16_LAUNCH_PE`); the stub goes on
  as if the engine had returned and, now that `_ISDEL.EXE` is a task of its own that waits for the stub, deletes the engine and
  its `.INI`. The fixture keeps a copy of the launched file and of the `.INI` files beside it in `LAUNCH/` of the disk
  (`app16_snapshot.c`); `test_installshield5_original_stubs` and `..._cd_on_drive_d` read them there (they read the files
  after the run before, when nothing deleted them).
- **Operator's Enter with several tasks.** The machine counts as idle only when the last 32 calls of all tasks are of at most 8
  kinds (a message loop, a module or file poll): a task laying out a dialog, or copying files with native code that runs no
  guest instruction between its calls (an MS Setup Toolkit `_MSSETUP.EXE` with LZEXPAND), makes just as close calls but of
  many kinds, and the Enter landed on its progress dialog, whose default button is Cancel (the MS Setup Toolkit run was cancelled).
- **`setup16.exe` (authored bootstrapper).** `WinExec` lets the started task run first, so the program yields before it looks at
  the engine module (a short engine is gone when `WinExec` returns); it polled `GetModuleUsage` before the first `Yield`.
- **Installed fonts (fixture).** A TrueType file a setup copies to `C:\WINDOWS\FONTS` goes to
  `build/host/win16/app-production/fonts-installed` (where the GDI font store looks for installed fonts); only an existing
  tracked Liberation file is read from `assets/fonts/liberation`. TipTap wrote its five TTF files into the tracked directory.

## Changes

`sdk/win16`: `rt/ldr16.c` (module database, self-load adoption, OSFIXUP policy, `GetModuleHandle` by file name),
`rt/heap16.c`, `rt/sel16.c`, `rt/desc16.h` (selectors of any RPL: a moveable handle is the selector minus one),
`host/run.c` (self-loader `NE_LoadAllSegments`, KERNEL 403/404/667/668/110/64/152, WIN87EM, local heap growth,
`FreeProcInstance`, stale-thunk callback), `host/tasks.c` (DDEML and WIN87EM builtins, self-load admission),
`host/win87em.asm` + `.inc`, `ui/inst16.c` (new: DDEML 26 exports, hooks, USER/GDI additions), `ui/exports.json` and
the generated tables (+7 hook rows), `ui/resources.c`, `ui/messages.c`, `ui/special.c`, `ui/core.c`,
`ui/runtime_binding.c|h`, `ui/runtime_kernel.c` (`get_version` for fixtures); run 2: `host/run.c` (task-owned vectors,
`ExitWindows` ends the session, `WinExec` yield), `host/host.h` (`task_vectors`, `session_end`), `ui/inst16.c`
(`ExitWindows` code mapping), `ui/core.c` + `ui/exports.c` (DC/GDI index reuse after `ReleaseDC`); run 3: `ui/messages.c`
(`prepare`: the window of a message call is expanded as any 16-bit HWND). Kernel:
`src/kernel/proc/win32/win16_dos.c` (descriptor of any RPL). No change to `abi.h` or a public SDK header: no syscall
or message number is added.

Tests: `tests/host/win16/test_inst16.py` (new), `apps/inst16.c`, `apps/selfload16.asm`, `app16_host_test.c`,
`app16_files.c`, `app16_registry.c`, `app16_gdi.c`, `app16_fiber.c` (new), `app16_snapshot.c` (new), `apps/setup16.c`, `test_apps.py`, `ui_api_test.c`, `x86run.c`, `rt16_host.c`, `rt16_test.c`, `test_rt16.py`,
`test_ui.py`; `tests/host/dosvm_guest_cpu.c` (x87 on the host FPU, below); `tests/host/win32/user32/user32_test.c`,
`win16_kernel_test.c`.

The fixture CPU had no floating point (libx86emu has none): `dosvm_guest_cpu.c` now runs each guest x87 instruction
on the host FPU through a one-instruction trampoline with the guest state loaded and saved around it (the host's own
x87 state is untouched); `GUEST_NO_X87` keeps the old "no coprocessor" model that the DOS suites use. Not supported
(unexpected event): FLDENV/FNSTENV/FRSTOR/FNSAVE, FISTTP, FCMOVcc.

Fixture-only facilities (environment variables of `app16_host_test.c`, documented there): `CIUKI_APP16_CDROM`,
`..._INSTRUCTIONS`, `..._DEFAULTS` (the operator's Enter at an idle dialog, also when the program only polls),
`..._SCRIPT` (typed text), `..._POLL_TICK`, `..._GETVERSION`, `..._LIVETRACE[=1:N]` (from the Nth ended task on), `..._DOSTRACE`, `..._PROGRESS`,
`..._STEP=FROM:TO` (per-instruction trace), `..._FIBERS[=:N]` (task switches and the task table), `..._LIVE=winexec|profile`,
`CIUKI_USER_ERRTRACE`. A task started by `WinExec` is a fiber of the harness: a native thread that runs only while it
holds the baton (up to four tasks besides the first, one per spare USER thread of the kernel model); the baton passes at
every yield of the Win16 host (`KERNEL.Yield`, `GetMessage`, `PeekMessage`, `WaitMessage`) and at every wait inside the
USER server; a message one task sends to a window of another is delivered by running the receiver's procedure as that
task (token and current task switched), as the production host does with real threads. The x87 state is saved and
loaded per task (`gcpu_fpu_save/load/reset`, WIN87EM `__WinEm87Save/Restore`).

## Tests

| Test | What it shows |
| --- | --- |
| `test_inst16.test_installer_engine_api` | an Open Watcom program with the calls of the four families: local heap growth, a moveable handle in `DS`/`ES`, WIN87EM, DDEML client of `PROGMAN` (`[CreateGroup]`, `[AddItem]`, `[ShowGroup]`, `[DeleteGroup]` land in the Start menu), `WH_CBT`/`WH_GETMESSAGE` hooks, the registration database, `WIN.INI`/`SYSTEM.INI` edits, `VerInstallFile` of an SZDD source, 30 distinct USER/GDI/KERNEL/DDEML/WIN87EM calls |
| `test_inst16.test_self_loading_program` | an authored self-loading NE (flag 0800h): `BootApp`/`LoadAppSeg` run and its program segment executes |
| `test_wise16_letris`, `_opera`, `_popdemo`, `test_mssetup_toolkit` | the completed installs above, with static and dynamic closure |
| `test_exit_windows_restart_does_not_return` | `ExitWindows(EW_REBOOTSYSTEM)` accepted ends the task (exit 120 on the old code, which returned) |
| `test_is3_acrobat_reader_16_own_gate` | the three-task chain of the original self-extractor to the product's own Windows 9x gate; the extractor removes its files |
| `test_is3_acrobat_reader_16_installs_on_windows_3x` | the same chain with the Windows 3.11 identity installs to "Setup is Complete!", Start menu group, files, extractor cleanup, 4 tasks end with `faults=0`; fails on the code before run 3 (the extractor never ends and then faults on the progress window) |
| `test_is3_tiptap_two_disks` | the completed InstallShield 3 install above, every file/INI/group/`ResultCode=0` asserted, no rollback; fails with shared protected-mode vectors and with the old `ExitWindows` |
| `test_ui.test_extended_api` (`ui_api_test.c`) | DC and GDI guest indices are reused after release, window handles are not; a message call on a forgotten window handle is expanded to a native handle no window has (fails with the strict conversion) |
| `test_rt16`, `test_ui`, `test_apps`, `test_execution`, `test_relocation`, `test_native_build`, ... | the existing suites with the new fixtures (`inst16.c` is in every unit build of `core.c` through `w16ui_inst16_shutdown_hook`) |

The original-installer tests skip without the local media (never tracked; receipts in `legacy/local/installers/<id>/`).

## Gaps

1. **`AR16E30.EXE` on Windows 98.** The product refuses Windows 9x (its own gate, "you are running Windows 95"); no completed
   install of this sample exists on a Windows 98 identity. A completed IS3 install on Windows 98 is shown by TipTap
   (`is3-tiptap`); `ar30-16` completes with the Windows 3.11 identity (`test_is3_acrobat_reader_16_installs_on_windows_3x`).
   Decision for the lead: accept TipTap as the `is3-16` acceptance sample for the QEMU `acc-installer-is3`, or provide a
   second IS3 setup that does not gate on the Windows version.
2. Production kernel path (`win16host.exe` in QEMU, `acc-installer-is3`) not run; host fixture only. The production host
   runs each task as a thread that ends with `ExitThread`, which destroys the windows of the thread
   (`w32_user_thread_exit`, kernel32 `core.c`); the fixture does the same for its fibers (see the decisions), so the
   behaviour is expected to carry over, but it was not run on the image.
3. `WH_CALLWNDPROC` for pointer-carrying messages; `WH_SYSMSGFILTER`, journal, hardware, debug hooks (Wine refuses
   them too).
