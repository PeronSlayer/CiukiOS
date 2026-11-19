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
| InstallShield 3 | `ar30-16` (`AR16E30.EXE`, Acrobat Reader 3.0 16-bit) | stage 1 (the self-extractor): 3.2 MB archive expanded, `SETUP.EXE` started, `_INST16.EX_` expanded to `_INS0433._MP` and started. Stage 2 (the extracted `SETUP.EXE`): the engine runs and reaches **the product's own gate**, which refuses Windows 95/98 ("requires Windows 3.1x - 16 bit, and you are running Windows 95"); that is the real behaviour of this installer on Windows 9x, not a host defect. **Not a completed install** | 178 M |
| InstallShield 3 | `is3-tiptap` (TipTap Lite 2.2.1, PolyVision 1996 shareware, two data disks) | `-s -f1D:\setup.iss`: engine runs, CTL3D registers its `WH_CBT` hook, 25 files of disk 1 decompressed to `C:\TipTap`, uninstall log written. **Stops where the data continues on `_SETUP.2`** (see Gaps). **Not a completed install** | 281 M |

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
- **Registration database** (`SHELL` REG.DAT API) tested through a small in-memory tree
  (`tests/host/win16/app16_registry.c`); on the image the real advapi32 registry answers.
- **Program Manager `AddItem`** keeps the server rule (the program must exist, `apps/w32srv/progman.c`); the fixture
  disk has a stand-in `C:\WINDOWS\WINHELP.EXE`, the Windows 98 base file the Setup Toolkit's `winhelp` item names.

## Changes

`sdk/win16`: `rt/ldr16.c` (module database, self-load adoption, OSFIXUP policy, `GetModuleHandle` by file name),
`rt/heap16.c`, `rt/sel16.c`, `rt/desc16.h` (selectors of any RPL: a moveable handle is the selector minus one),
`host/run.c` (self-loader `NE_LoadAllSegments`, KERNEL 403/404/667/668/110/64/152, WIN87EM, local heap growth,
`FreeProcInstance`, stale-thunk callback), `host/tasks.c` (DDEML and WIN87EM builtins, self-load admission),
`host/win87em.asm` + `.inc`, `ui/inst16.c` (new: DDEML 26 exports, hooks, USER/GDI additions), `ui/exports.json` and
the generated tables (+7 hook rows), `ui/resources.c`, `ui/messages.c`, `ui/special.c`, `ui/core.c`,
`ui/runtime_binding.c|h`, `ui/runtime_kernel.c` (`get_version` for fixtures). Kernel:
`src/kernel/proc/win32/win16_dos.c` (descriptor of any RPL). No change to `abi.h` or a public SDK header: no syscall
or message number is added.

Tests: `tests/host/win16/test_inst16.py` (new), `apps/inst16.c`, `apps/selfload16.asm`, `app16_host_test.c`,
`app16_files.c`, `app16_registry.c`, `app16_gdi.c`, `x86run.c`, `rt16_host.c`, `rt16_test.c`, `test_rt16.py`,
`test_ui.py`; `tests/host/dosvm_guest_cpu.c` (x87 on the host FPU, below); `tests/host/win32/user32/user32_test.c`,
`win16_kernel_test.c`.

The fixture CPU had no floating point (libx86emu has none): `dosvm_guest_cpu.c` now runs each guest x87 instruction
on the host FPU through a one-instruction trampoline with the guest state loaded and saved around it (the host's own
x87 state is untouched); `GUEST_NO_X87` keeps the old "no coprocessor" model that the DOS suites use. Not supported
(unexpected event): FLDENV/FNSTENV/FRSTOR/FNSAVE, FISTTP, FCMOVcc.

Fixture-only facilities (environment variables of `app16_host_test.c`, documented there): `CIUKI_APP16_CDROM`,
`..._INSTRUCTIONS`, `..._DEFAULTS` (the operator's Enter at an idle dialog, also when the program only polls),
`..._SCRIPT` (typed text), `..._POLL_TICK`, `..._GETVERSION`, `..._LIVETRACE`, `..._DOSTRACE`, `..._PROGRESS`,
`..._STEP=FROM:TO` (per-instruction trace), `CIUKI_USER_ERRTRACE`. A task started by `WinExec` runs nested in its
parent's wait; a message it sends to a parent window is delivered by running the parent's procedure as the parent
task (token and current task switched), as the production host does with real threads.

## Tests

| Test | What it shows |
| --- | --- |
| `test_inst16.test_installer_engine_api` | an Open Watcom program with the calls of the four families: local heap growth, a moveable handle in `DS`/`ES`, WIN87EM, DDEML client of `PROGMAN` (`[CreateGroup]`, `[AddItem]`, `[ShowGroup]`, `[DeleteGroup]` land in the Start menu), `WH_CBT`/`WH_GETMESSAGE` hooks, the registration database, `WIN.INI`/`SYSTEM.INI` edits, `VerInstallFile` of an SZDD source, 30 distinct USER/GDI/KERNEL/DDEML/WIN87EM calls |
| `test_inst16.test_self_loading_program` | an authored self-loading NE (flag 0800h): `BootApp`/`LoadAppSeg` run and its program segment executes |
| `test_wise16_letris`, `_opera`, `_popdemo`, `test_mssetup_toolkit` | the completed installs above, with static and dynamic closure |
| `test_is3_acrobat_reader_16`, `test_is3_tiptap_first_disk` | the InstallShield 3 stages above |
| `test_rt16`, `test_ui`, `test_apps`, `test_execution`, `test_relocation`, `test_native_build`, ... | the existing suites with the new fixtures (`inst16.c` is in every unit build of `core.c` through `w16ui_inst16_shutdown_hook`) |

The original-installer tests skip without the local media (never tracked; receipts in `legacy/local/installers/<id>/`).

## Gaps

1. **InstallShield 3 completed install.** The two IS3 samples do not reach "install finished": `AR16E30.EXE` refuses
   Windows 9x by design; TipTap's data continues on `_SETUP.2` and the silent mode has no answer for the disk change
   (an interactive run reaches the user-information dialog; typing into it through the fixture was not made to work).
   Needed: a lawful IS3 16-bit sample whose data is one library (the discmaster candidates found are CD launchers
   with data beside the library, or multi-disk) or an operator script for the interactive dialogs.
2. **`-sms` hand-off.** The original self-extractor starts `SETUP.EXE -sms`, whose engine exits at once on the host
   ("Setup Initialization Error 105"); the same `SETUP.EXE` run on its own works. Cause not found.
3. Production kernel path (`win16host.exe` in QEMU, `acc-installer-is3`) not run; host fixture only.
4. `WH_CALLWNDPROC` for pointer-carrying messages; `WH_SYSMSGFILTER`, journal, hardware, debug hooks (Wine refuses
   them too).

---

# Lane `instwin16b`: Microsoft Setup Toolkit, ACME 16-bit, 16-bit self-extractors (2026-11-18)

The lead split the directive into two lanes at 21:59; this lane owns the Microsoft Setup Toolkit (`SETUP.EXE` +
`_MSSETUP.EXE`, `SETUP.LST`, `MS*STF.DLL`, VB3/VB4-16 `setup1`), ACME 16-bit and the PKSFX/WinZip/MicroHelp 16-bit
self-extractors. The other lane (`instwin16`) owns InstallShield 3, Wise 16, DDE and the shared export tables; the shared
exports this lane needed are one block at the end of `exports.json` and of `inst16.c` (below) so both lanes merge. Host
evidence only (the Win16 host's portable fixture); QEMU and the trial machine stay with the lead.

## Result per sample

| Family | Sample (local, receipt beside it) | Result on the host | Guest instructions |
| --- | --- | --- | --- |
| MicroHelp SFX 16-bit (NE, ZIP payload) | `sfx-nfs2sea` (`NFS2SEA.EXE`, Need for Speed II 3Dfx demo) | **completes**: "Extraction Complete!", all 77 files of the archive written with the right CRC-32 | 459 M |
| WinZip Self-Extractor 16-bit | `acme-ppview16` (`PPVIEW16.EXE`, PowerPoint Viewer 97 for Windows 3.x) | **completes**: "36 file(s) unzipped successfully", every file with the right CRC-32 (before this lane: "WinZip Self-Extractor header corrupt", see Decisions: the 9x LFN interface) | 502 M |
| ACME 16-bit | the extracted `SETUP.EXE` (bootstrap) + `ACMSETUP.EXE` + `MSSETUP.DLL` + `MSCPYDIS.DLL` + `TRANS16.DLL` + `TRANS16.STF` | with the Windows 3.1 `GetVersion` (fixture `CIUKI_APP16_GETVERSION=0a03`): **completes**: Welcome, EULA, install type, group name, file copy, OLE2 files, `regedit /s ole2.reg` through `ShellExecute`, Program Manager group `Microsoft Office\PowerPoint Viewer`, `WININIT`/`_MSSETUP.BAT`, ending in `ExitWindowsExec` for the restart the product asks for. On the host's own Windows 9x version the product's `WarnOn32BitOS` refuses ("designed to run on Windows 16-bit operating systems ... you are running a 32-bit Windows"), the real behaviour of this product on Windows 95/98, not a host defect | 4.9 M (install), 1.4 M (refusal) |
| ACME 16-bit | `acme-pp8trans` (`PP8TRANS.EXE`, PowerPoint 97 Translator for PowerPoint 4.0) | engine runs the STF script to the product's own precondition (`CheckPPV`: PowerPoint 4.0 or the Viewer must be installed); "was not completed successfully" with no fault. **Not a completed install** (needs a PowerPoint 4.0) | 1.0 M |
| ACME 16-bit bootstrap | `acme-excelvwr` (`EXCELVWR.EXE`, Excel Viewer 1995) | the 16-bit `SETUP.EXE` expands `XLVIEW1.CAB` (MSCF) itself and hands off to the 32-bit `ACMSETUP.EXE` through `WinExec` of a PE (`APP16_LAUNCH_PE ... /T xlview.stf /S D:\`, the fx-installcompat semantics); the 32-bit engine is the PE lane's | 152 M |
| Microsoft Setup Toolkit (Win 3.x) | `mssetup-wing` (WinG SDK) | unchanged from the first lane: completes | 37 M |
| Microsoft Setup Toolkit, VB3 `setup1` bootstrap | `vb3-setupk` (`SETUPK.EXE`: the toolkit update's original 1993 `SETUP.EXE` 1.00.004 bootstrap) | the **original bootstrap** runs on the host unchanged: it reads `SETUP.LST`, expands `VER.DL_`, copies the second stage to the Windows directory, starts it with the source directory (`D:`) on its command line and waits for it; the second stage is an **authored stand-in** for a VB-built `SETUP1.EXE` (`apps/vbsetup1.c`: `VerFindFile`/`VerInstallFile` of the expanded `VER.DL_`, a PROGMAN group by DDE, an INI entry) and ends with exit 55 after every step. A VB-compiled `SETUP1.EXE` itself is **not** run: it needs `VBRUN300.DLL`/`VB40016.DLL`, the VBX set and `SETUPKIT.DLL` of the product, none of which a lawful sample has been found for (Gaps 1). The test passes on the unmodified baseline too (this family needed no runtime change): it is regression coverage, not a fix | 0.5 M |

Static closure of every launcher, engine and library NE of ACME (imports of the product's own `MSSETUP`, `MSCPYDIS`,
`TRANS16`, `ACMSETUP` resolve to the shipped files): no missing import; dynamic closure: every `module.ordinal` any
run called is in the implemented export set.

## Sources (Wine 10.0, tag `wine-10.0`, https://github.com/wine-mirror/wine/tree/wine-10.0)

| Behaviour | Wine file and function |
| --- | --- |
| first task of an EXE uses the module's own DGROUP; only a second instance copies it | `dlls/krnl386.exe16/ne_module.c` `NE_StartTask` (`NE_DoLoadModule` -> `NE_GetInstance` for the first instance; `NE_CreateSegment`/`NE_LoadSegment` of the autodata only when `pModule->count > 0`) |
| `LoadModule`/`WinExec` returns after the new task started | `ne_module.c` `NE_CreateThread` (`DirectedYield16(hTask)` until `pTask->hInstance` is set) |
| the 71h long-file-name functions and the set Wine maps | `dlls/krnl386.exe16/int21.c` `INT21_LongFilename` (0x39, 3A, 3B, 41, 43, 47, 4E, 4F, 56, 60, 6C, A0...) |
| `lstrcpy`/`lstrcat`/`lstrcpyn` answer 0 for a bad pointer | `dlls/krnl386.exe16/kernel.c` `lstrcpy16`, `lstrcat16`, `lstrcpyn16` over KERNEL32 `lstrcpyA` (access violation caught, NULL returned) |
| `RemoveProp`, `GetProp`, `SetProp`, `GetClassLong`, `HideCaret`, `ShowCaret`, `GetCapture`, `ExcludeUpdateRgn` | `dlls/user.exe16/window.c` (`RemoveProp16` .. `ExcludeUpdateRgn16`), spec ordinals 24, 25, 26, 131, 166, 167, 236, 238 |
| `WNetAddConnection` (WN16_NET_ERROR 2), `WNetCancelConnection` (WN16_NOT_SUPPORTED 1) | `dlls/user.exe16/network.c`, spec 517, 518 |
| `Escape`, `RectVisibleOld`, `GetNearestColor`, `CreateDiscardableBitmap`, `GetRasterizerCaps` | `dlls/gdi.exe16/gdi.c` (`Escape16`, `RectVisible16`, `GetNearestColor16`, `CreateDiscardableBitmap16`, `GetRasterizerCaps16`), spec 38, 104, 154, 156, 313 |
| `ShellExecute` returns the low word of the native HINSTANCE | `dlls/shell.dll16/shell.c` `ShellExecute16` (`HINSTANCE_16(WOWShellExecute(...))`) |

`tests.host.win16.test_ui.test_export_ordinals_match_wine` compares every added `(module, ordinal, name)` with the Wine
spec files. Microsoft behaviour taken from documentation not re-read this session: the Windows 95 long-file-name
interface answers an unsupported 71h function with CF=1, AX=7100h (Microsoft Windows 95 DDK/Ralph Brown's list, the
convention the shipped WinZip SE and Setup Toolkit rely on); `SETUP.EXE` / `SETUP.LST` / `SETUP1.EXE` roles of the
Visual Basic Setup Toolkit: Microsoft KB Q89572, "The Microsoft Setup Toolkit for Windows -- A Tutorial".

## Decisions and deviations

- **First instance = the module's DGROUP** (`rt/ldr16.c` `w16_ldr_new_instance`, `w16_module.first_instance_taken`).
  Before, every task got a copy; ACME's `ACMSETUP.EXE` loads `DS` from a relocation (`mov ax,DGROUP; mov ds,ax`) inside
  its callbacks and read an empty copy of the globals its `WinMain` had set (`les bx,[global]` with a null selector,
  fault at the first dialog action). The segment is handed out once; a later task of a module that is still loaded gets
  a fresh load, as before.
- **`WinExec`/`LoadModule` of an NE yields to the new task** (`host/run.c` `load_command`): ACME's bootstrap calls
  `FindWindow` for the child right after `WinExec` and removes its files when the child has not appeared.
- **9x LFN interface of DOS3Call** (`host/run.c`, before the INT 21h backend): the functions whose registers equal
  their short form are forwarded (7139/713A/713B/7141/7147/7156 -> 39/3A/3B/41/47/56, 7143 BL=0/1 -> 43, 7160 CL=0..2 ->
  60, 716C -> 6C); every other 71h subfunction answers CF=1 AX=7100h. WinZip SE 2.x calls 7160h then 716Ch on its own
  image because `GetVersion` reports DOS 7; without it the stub shows "header corrupt". LFN find/volume functions are
  not served (the shared DOS file personality has one name space); an application that needs them falls back to
  the 8.3 functions, as on a system without LFN.
- **`ShellExecute16` result**: low word of the native value, 33 if that is 32 or less; before, the adapter tried to turn
  it into a registered Win16 instance and failed the call.
- **`lstrcpy`/`lstrcat`/`lstrcpyn` with a null source or destination** answer 0 (Wine); before, the bridge failed the task.
- **16-bit handle table** (`ui/core.c`): ACME creates and destroys ~100 dialogs; the guest handles of their child windows
  are never told about. When the 2048-entry table is full, the entries whose native window no longer exists
  (`IsWindow`, window ids are never reused) are retired first, then the entry retired the longest ago is reused;
  before, every USER call failed with "win16-handle-table-full" near the end of the install. No alias of a live object
  can occur; a stale handle can alias a new one only after the table has turned over.
- **Fixture facilities** (`app16_host_test.c`, documented there): `ShellExecuteA` and `ExitWindowsEx` natives that record
  the request (`APP16_SHELLEXECUTE`, `APP16_EXITWINDOWS`; the second ends every task at its return, as the kernel ends
  the session), a `MAP_32BIT` arena for the message-scope blocks (the cross-task queue carries `lParam` in 32 bits, so a
  pointer `lParam` of a sent message such as a broadcast `WM_WININICHANGE` with a section name needs a low address, as in
  the 32-bit kernel), `CIUKI_APP16_CODEDUMP=BEFORE,AFTER` (code bytes around a faulting `CS:EIP`).
- **`CIUKI_APP16_GETVERSION=0a03`** is the only way an ACME 16-bit product with a 16-bit-OS check runs to its end on this
  host; it is a fixture facility, not a runtime setting.

## Changes (this lane, on top of the first lane's commit)

`sdk/win16`: `rt/ldr16.c`, `rt/rt16.h` (first instance), `host/run.c` (WinExec yield, 71h forwarding, session-end exit),
`ui/inst16.c` (new block at the end: 15 exports), `ui/exports.json` + the four generated tables (a block at the end),
`ui/special.c` (one line), `ui/internal.h` (declarations, `forgotten`, `forgotten_next`), `ui/core.c` (handle table),
`ui/exports.c` (`ShellExecute`), `ui/kernel.c` (null `lstrcpy`). No change to `abi.h` or a public SDK header: no syscall
or message number is added. No kernel file is touched.

New exports (all `strategy: special`, Wine 10.0 cited above): USER 24 `RemoveProp`, 25 `GetProp`, 26 `SetProp`, 131
`GetClassLong`, 166 `HideCaret`, 167 `ShowCaret`, 236 `GetCapture`, 238 `ExcludeUpdateRgn`, 517 `WNetAddConnection`,
518 `WNetCancelConnection`; GDI 38 `Escape`, 104 `RectVisibleOld`, 154 `GetNearestColor`, 156
`CreateDiscardableBitmap`, 313 `GetRasterizerCaps`. Deviations: `GetClassLong` of `GCL_WNDPROC`/`GCL_MENUNAME` has no
16-bit thunk here and fails by name; `Escape` implements the cases whose records Wine widens (INT16-in group,
POINT16-out group, NEXTBAND, SET_BOUNDS, SET_CLIP_BOX, the no-data forwards) and answers 0 for the others;
`GetRasterizerCaps` answers `TT_AVAILABLE | TT_ENABLED` without a native call (the image's GDI32 has none).

Tests: `tests/host/win16/test_inst16.py` (`test_acme_engine_api`, `test_microhelp_sfx_nfs2sea`,
`test_winzip_sfx16_ppview16`, `test_acme16_ppview97_installs`, `test_acme16_ppview97_refuses_win9x`,
`test_acme16_translator_precondition`, `test_acme16_cabinet_bootstrap_hands_off_to_32bit`, `test_vb3_setup_toolkit_bootstrap`), `apps/acme16.c`, `apps/vbsetup1.c` (an Open
Watcom fixture: the properties, GDI/USER additions, null-safe string calls and the 71h interface), `app16_host_test.c`,
`app16_gdi.c`; two existing tests were adapted to the new semantics: `test_rt16.py` `test_instances_discard_and_reload` (the first task gets the module's own DGROUP) and the `setup16.c` fixture of `test_apps.py` `test_setup_toolkit_installer` (`WinExec` returns after the engine ran, so the fixture yields once before `GetModuleUsage`). The original-installer tests skip without the local media (never tracked; receipts in
`legacy/local/installers/<id>/`).

## Gaps (this lane)

1. **VB-built `SETUP1.EXE` (VB3/VB4-16)**: the toolkit's own `SETUP.EXE` bootstrap runs (test above) with an authored second stage, but no
   lawful VB-built `SETUP1.EXE` with its `VBRUN300.DLL`/`VB40016.DLL`, VBX files and `SETUPKIT.DLL` was found (the Microsoft sample
   `SETUPK.EXE` ships the toolkit's sources, not a built setup; `SETUPWIZ.EXE` stops at the missing `SETUPKIT.DLL`). A VB-built `SETUP1.EXE` imports the Visual Basic runtime, a 16-bit VB runtime
   on the Win16 host being a larger item than this directive. Needed: a 1995-1997 shareware setup made
   with the VB3/VB4 Setup Wizard (its `SETUP.EXE`, `SETUP.LST`, `SETUP1.EXE`, `VBRUN300.DLL`/`VB40016.DLL`).
2. **ACME 16-bit completion on Windows 9x**: the two lawful ACME 16-bit samples found (PowerPoint Viewer 97 for 3.x,
   PowerPoint 97 Translator) refuse a 32-bit OS or need PowerPoint 4.0; the full install above uses the Windows 3.1
   `GetVersion`. A 16-bit ACME product that installs on Windows 95/98 (Office 4.x/95 era) would close it.
3. **LFN find/volume functions** (714E/714F/71A0/71A1) answer "not supported"; Wine serves them. Needs the shared DOS
   file personality to know long names (kernel, not this lane).
4. The production kernel path (QEMU, `acc-installer-*`) is not run; host fixture only.
