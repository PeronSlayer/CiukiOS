# fx-is5win16 — original InstallShield 5 16-bit stubs on the Win16 host

Directive: `docs/directives/fx-is5win16.md` (in git history) (gap 2 of fx-installcompat; the
Win16 contract requires the original IS5 stub to execute). Host evidence
only; QEMU and hardware evidence remain with the lead. This is the Windows
3.1/95 Win16 subsystem (KRNL386/USER/GDI semantics in one Win16 group);
NT's NTVDM/WOW is not involved.

## Sources

- Microsoft Windows 3.1 Programmer's Reference, Volume 2: Functions (1992),
  [bitsavers copy](https://www.mirrorservice.org/sites/www.bitsavers.org/pdf/microsoft/windows_3.1/Windows_3.1_Programmers_Reference_Volume_2_Functions_1992.pdf):
  LoadLibrary (p. 577), LoadModule (pp. 582–583), OpenFile and WinExec
  (pp. 983–984) give the same search order for a name without a path:
  "1. The current directory. 2. The Windows directory … 3. The Windows
  system directory … 4. The directory containing the executable file for
  the current task … 5. The directories listed in the PATH environment
  variable. 6. The list of directories mapped in a network."
- [Microsoft KB Q141969](https://techshelps.github.io/MSDN/KB/Source/win32sdk/q141969.htm)
  (Windows 95, Known16DLLs): the same order for 16-bit DLLs; a Known16DLLs
  entry starts in the system directory.
- Wine 10.0 (`build/downloads/wine-10.0.tar.xz`, read 2026-11-17):
  `dlls/krnl386.exe16/krnl386.exe16.spec`, `user.exe16.spec`,
  `gdi.exe16.spec`, `keyboard.drv16.spec` (ordinals, argument words);
  `krnl386.exe16/global.c` (LockSegment16, UnlockSegment16, GetFreeSpace16),
  `task.c` (SetErrorMode16, GetDOSEnvironment16, FatalAppExit16),
  `file.c` (WIN16_hread, _hwrite16, OpenFile16, get_search_path),
  `user.exe16/user.c` (DrawText16, EqualRect16, SubtractRect16,
  IntersectRect16, SelectPalette16, RealizePalette16, AnsiUpper16/Lower16,
  AnsiUpperBuff16/LowerBuff16, AnsiNext16, AnsiPrev16, LoadString16,
  LoadIcon16/LoadBitmap16 → LoadImage16), `message.c` (IsDialogMessage16),
  `window.c` (Get/SetWindowPlacement16, IsWindow16), `dialog.c`
  (DialogBoxParam16), `user_private.h` (WIN_Handle32), `gdi.exe16/gdi.c`
  (UnrealizeObject16, ExtTextOut16, GetSystemPaletteEntries16).
  KERNEL.1 FatalExit is a `stub` in Wine; its behaviour follows Wine's
  KERNEL32 FatalExit (ExitProcess with the code) and the Windows 3.1 SDK
  (a debugging aid that ends the application).
- Raymond Chen, "Call to Undefined Dynalink" / KB Q96336 (already cited by
  `sdk/win16/rt/thunk16.c`): Windows binds a missing import to a fatal stub
  instead of refusing the load, so the IS5 decision needs its own check.
- Existing records: `docs/validation/fx-installcompat.md` (Part 1c),
  `docs/design/installshield5-bootstrap.md`,
  `docs/design/win16-subsystem-contract.md` §1 (original-execution gate).

## Static closure (before)

`scripts/win16/closure.py` over the stub family (census metadata only, files
read in place): the owner's Worms Armageddon `Install.exe` + `_setup.dll`,
three IS5 stubs with `_SETUP.DLL` from ISP sign-up kits on a 1998 shareware
CD, one from the owner's Windows 98 Resource Kit media, and two `_ISDEL.EXE`.
Worms: 166 demands, 23 reported missing; the other four sets: 21 each (the
same set without USER.370/431). One of the 23, KEYBOARD.6 OemToAnsi, was
exported already: `closure.exports()` did not read run.c's `SND()`/`KBD()`
driver rows (fixed). After the change every set closes.

## Exports added

| Module | Ordinals | Implementation |
| --- | --- | --- |
| KERNEL | 1 FatalExit, 23 LockSegment, 24 UnlockSegment, 107 SetErrorMode, 131 GetDOSEnvironment, 137 FatalAppExit, 169 GetFreeSpace, 348 hmemcpy, 349 _hread, 350 _hwrite | `sdk/win16/host/run.c` `kernel()`; -1 means DS for Lock/UnlockSegment (lock count), per-task error mode passed to KERNEL32, the task's environment block now ends with the DOS program tail (word 1, path) as Wine builds it, GlobalMemoryStatus dwAvailVirtual capped at MAXLONG, huge transfers by __AHINCR tiles (_hread clamps to the selector limit), FatalAppExit's system-modal MessageBoxA unless SEM_NOGPFAULTERRORBOX, both Fatal* end the task like INT 21h 4Ch |
| USER | 85 DrawText, 90 IsDialogMessage, 118 RegisterWindowMessage, 244 EqualRect, 282 SelectPalette, 283 RealizePalette, 370/371 Get/SetWindowPlacement, 373 SubtractRect, 431/432 AnsiUpper/AnsiLower, 433–436 IsCharAlpha/AlphaNumeric/Upper/Lower, 437/438 AnsiUpperBuff/AnsiLowerBuff, 472 AnsiNext, 473 AnsiPrev | `sdk/win16/ui/compat31.c` (special adapters, RECT16/WINDOWPLACEMENT16 widened and written back as Wine does; IsDialogMessage: key messages to IsDialogMessageA, others translated and dispatched to the dialog or its child, else FALSE); 118 and 433–436 are typed rows |
| GDI | 150 UnrealizeObject, 351 ExtTextOut, 375 GetSystemPaletteEntries | `compat31.c`: INT16 widths and RECT16 widened for ExtTextOutA |

Siblings of the same adapters were added with them (AnsiLower, the Buff
forms, IsChar*, SetWindowPlacement, hmemcpy, _hwrite): the defect class is
"the IS5 stub family's 16-bit API surface", not the 23 names alone.

## Defect classes found by the dynamic trace (all fixed)

The trace runs the original stubs on the production host
(`tests/host/win16/app16_host_test.c`, libx86emu RUN backend, production
USER32/GDI32), so each was a real failure of an original program:

1. **A missing resource killed the task.** LoadString/LoadMenu/
   LoadAccelerators/DialogBox(Param)/CreateDialog(Param) and LoadIcon/
   LoadCursor/LoadBitmap failed the bridge (`win16-resource-not-found…`,
   `win16-image-resource`). Wine returns 0 when FindResource16 fails; the
   stubs probe optional strings and icons. `resources.c`, `images.c`.
   LoadString with a NULL buffer returns the string length (LoadString16).
2. **KERNEL.102 DOS3Call was not INT 21h.** It reached the DOS backend
   directly, so AH=4Ch did not end the task (the MSC runtime exits this
   way), and 25h/35h/30h/48h/49h/4Bh bypassed the host. DOS3Call now takes
   the INT 21h path after its far return (`run.c w16_host_event`).
3. **OpenFile.** OF_EXIST returned 0 (Windows and Wine return the closed
   handle; IS5's `FileExists` tests `> 0` and then dereferenced a NULL file
   object); a name without a path was not searched; szPathName was not
   qualified; Reserved1/2 lacked the DOS date/time; OF_DELETE returned the
   DOS result instead of 1. `files.c w16_host_openfile` follows OpenFile16
   with the Windows 3.1 order and TRUENAME (INT 21h 60h).
4. **A destroyed window handle killed the task.** IS5 calls IsWindow on its
   status window after DestroyWindow. Window arguments of USER calls now go
   through `w16ui_window32` (Wine WIN_Handle32/HWND_32): a guest HWND that
   names no live window becomes a native handle no window has (w32srv
   window ids are never reused; bit 31 is never an id), so IsWindow returns
   FALSE and other calls fail the way USER32 fails them. Bridge identity
   checks keep the strict `w16ui_handle32`.
5. **Win16 search order** (fx-installcompat gap 8). The host searched the
   task directory first, then the current directory, system before Windows.
   The primary source gives current directory, Windows, system, task
   directory, PATH. One function, `w16_search` (search.c), now serves
   LoadLibrary/LoadModule/WinExec (`main.c find_image`) and OpenFile.
   Known16DLLs (Windows 95) is not modelled: CiukiOS has no 16-bit system
   DLLs on disk that it would redirect.

## Host trace result

| Stub | Media | Result |
| --- | --- | --- |
| ISP kit 1 (IS5, 1997) | complete | runs to the hand-off: expands `_INST32I.EX_` (engine `_INS0432._MP`, a 674816-byte PE), writes `_INS0432.INI` (`[CommandLine]` form), `_isenv31.ini`, `_iserr31.ini`, `_delis43.ini`, then **WinExec of the 32-bit engine** (`APP16_LAUNCH_PE "C:\WINDOWS\_INS0432._MP"`); exit 0, no fault |
| ISP kit 2, Resource Kit stub (IS5, 1996–97) | complete | same hand-off, the engine command line passed directly (`-fA:\SETUP.INS -z1 -cx -xC:\WINDOWS\`); exit 0 |
| Worms Armageddon `Install.exe` | incomplete local copy (no `SETUP.LID`, `SETUP.INS`, `_INST32I.EX_`, `LAYOUT.BIN`) | with authored stand-ins for the first three: loads `_SETUP.DLL` and runs its LibMain (GetDOSEnvironment, LockSegment, LocalAlloc), localisation, then its own dialog "cannot find the layout file A:\LAYOUT.BIN"; exit 0, no fault. The hand-off needs the complete CD (QEMU/trial machine) |

The handoff format differs between IS5 versions (`[CommandLine]` INI versus
the raw line `is5boot` writes for the Half-Life disc): running the original
stub removes that dependency on a reverse-engineered format.

Next class (not in this directive): an ISP kit that uses the 16-bit engine
(`_INST16.EX_`, a 502464-byte NE `install.exe`) needs DDEML and WIN87EM
modules and 28 more USER/GDI entries (closure of the extracted engine,
metadata only); its WinExec fails with "unable to run a program". That is
the contract's IS3 (16-bit engine) gate.

## Primary path and fallback

- Kernel (`src/kernel/proc/win32/personality.c`, `is5boot.h`):
  `is5_admitted()` keeps the old admission (Windows NE + SETUP.INS +
  `_INST32?.EX_`, or `_ISDEL.EXE` with its cleanup record). An admitted stub
  goes to the Win16 host like any Windows NE:
  `[win32] is5 path=win16 pid=N`. The bootstrap starts from the kernel only
  when the host cannot take the stub:
  `[win32] is5 path=fallback reason=win16-refused|win16-member-launch|win16-host-missing rule=… pid=N`.
- Win16 host (`sdk/win16/host/main.c`): before the stub runs, the static
  imports of the stub and its `_SETUP.DLL` are checked against the builtin
  exports (`w16_host_missing_import`, run.c); a missing entry, or a stub
  the Win16 loader refuses, starts `C:\System\Win32\is5boot.exe "<stub>"
  <tail>`, waits for it and exits with its code:
  `[win32] is5 path=fallback reason=missing-import:USER.85 module=SETUP.EXE pid=N`
  or `reason=win16-load-error:N` (kernel `diagnostics.c`, accepted once per
  process and only from a Win16 group member).
- The authored medium of `acc-installshield5` (a header-only NE, no code)
  therefore still reaches `is5boot.exe`, now through the host's
  `win16-load-error` fallback.

## Tests (all fail on the previous code)

| Test | Old code |
| --- | --- |
| `tests.host.win16.test_closure` `test_installshield5_stub_import_set` (34 demands incl. KEYBOARD.6/SOUND.1) | 34 missing |
| `tests.host.win16.test_apps` `test_installer_stub_api` (`apps/compat16.c`, exit 88; DOS3Call 42, FatalAppExit 255 + box, FatalExit 33) | undefined dynalink at the first new call |
| `tests.host.win16.test_apps` `test_installshield5_original_stubs` (local originals, skipped when absent; hand-off asserted for complete media) | fault at the first missing import |
| `tests.host.win16.test_execution` `test_production_dispatcher`: search order, `w16_host_missing_import` | functions absent |
| `tests.host.win32.test_kernel_core` IS5 admission: Win16 path with the host image, fallback records, host fallback record | always `is5boot.exe`, no records |

## Proposed QEMU / trial-machine evidence

- `acc-installshield5` (existing): additionally wait for
  `^\[win32\] is5 path=win16 pid=\d+$` and
  `^\[win32\] is5 path=fallback reason=win16-load-error:\d+ module=SETUP\.EXE pid=\d+$`
  before the existing `is5boot.exe` start record.
- New `acc-is5-win16-original` (local-only, pending media): the owner's
  complete Worms Armageddon CD in the drive, `D:\Install.exe` (or
  `D:\SETUP.EXE`) from Run. Records: `[win32] is5 path=win16 pid=<stub>`,
  no `is5 path=fallback`, `[win32] start pid=… exe=…\_INS\d{4}\._MP` with
  the stub's pid as parent, the engine's first dialog window record, and no
  `win16-undefined-dynalink`/`[win32] crash` for the stub pid.
