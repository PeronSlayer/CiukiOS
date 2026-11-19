# w32crash: two installers end at ntdll+0x1c00a with code c000000d

Trial record (update upd12f, 2026-11-19; private serial logs read in place):

- Worms Armageddon `D:\Setup.now.exe` (Sold Out "Setup.Now [PreLoad]", Visual Basic 5):
  `load check=missing-export:SearchTreeForFile module=imagehlp.dll`, a string-table load of
  MSVBVM50 (`module=251658240` = 0x0F000000), then
  `crash ... code=c000000d module=ntdll.dll+0001c00a eip=7001c00a r=00000060,...,00000018,...`;
- GTA III `D:\Setup.exe` (InstallShield 6 bootstrap): `stub uxtheme.dll!OpenThemeData`,
  `stub uxtheme.dll!GetWindowTheme`, a 10 s wait for its `IKernel.exe` COM server, two
  `__wine_dbg_*` lookups, then the same crash record with the same registers.

## What ntdll+0x1c00a is

The deployed `ntdll.dll` (SHA-256 `e669b946...91ff3`, the hash `build/base/upd12f-build-manifest.json`
records for `/System/Win32/ntdll.dll`, image base 0x70000000) disassembles at 0x7001bfc0 to the
services `resume()` of `sdk/win32/services/ciuki.c`:

```
7001bfcc  movl $0x1,-0x24(%ebp)   ; header version 1
7001bfd3  movl $0x18,-0x20(%ebp)  ; size 24
7001bfda  movl $0x8,-0x1c(%ebp)   ; W32_CONTINUE
7001bfe8  movl %eax,-0x14(%ebp)   ; context pointer
7001bff5  movl $0x60,%eax         ; CIUKI_SYS_W32 (call 96)
7001bffa  movl $0x18,%ecx
7001c008  int  $0x80
7001c00a  popl %ebp               ; <- crash EIP
7001c00b  pushl $0xc000000d ; call w32_terminate
```

EAX=0x60 and ECX=0x18 are the syscall number and record size; EIP is the return address of the
`int $0x80`. The record is the kernel's: `w32_continue` (`src/kernel/proc/win32/exception.c`) called
`w32_context_validate` and, on a refusal, `crash(t, tf, W32_STATUS_INVALID_PARAMETER)` with the
syscall trap frame. Both programs died in NtContinue, not in a stub: ntdll's `resume()` is the end
of every RtlUnwind (`w32_unwind_c`) and of every handler that answers
EXCEPTION_CONTINUE_EXECUTION.

## Why the kernel refused: the debug-register fields

`w32_context_validate` refused a CONTEXT whose `Dr0..Dr7` fields were not all zero, whatever
`ContextFlags` said. ntdll's `RtlCaptureContext` (`sdk/win32/ntdll/context.S`) writes flags
0x1000f (CONTROL|INTEGER|SEGMENTS|FLOAT) and those parts only, as Windows and Wine do; the
`RtlRaiseException` and `RtlUnwind` entry points capture into a 716-byte area of their own stack
that they never clear. Its debug fields therefore hold whatever earlier, deeper calls left there:
zero on a fresh stack, non-zero after e.g. a Wine `__wine_dbg_output` formatting pass. Both trial
crashes follow such calls.

Reproduced on H1 (the installer census's i386 host, `tests/host/win32/installers`) with the
upd12f builds of the integration tree, a temporary print in the H1 continue stand-in (removed):

| Program | ContextFlags | Dr0..Dr7 fields | EIP |
| --- | --- | --- | --- |
| Worms PreLoad, after `missing-export:SearchTreeForFile` | 0x1000f | 548269924, 1879101056, 1610973920, 1610973920, 0, 1610981176 | 0x0F0FF085 (MSVBVM50) |
| IS6 bootstrap (`is6-mdk2` sample), after the uxtheme stubs | 0x1000f | 1879101056, 1610973920, 1610973920, 0, 536942200, 547151256 | 0x74660F20 (reused Wine DLL) |
| IS6 `IKernel.exe` | 0x1000f | non-zero in 30 of 31 continues | MSVC code and Wine DLLs |

The kernel-delivered contexts (flags 0x1002f) had zero debug fields. H1 never failed because its
continue stand-in (`tests/host/win32/adapter/linux.c`) sanitized instead of validating: the host
twin and the kernel disagreed on this class.

The crash is the same class for any program whose exception path goes through RtlUnwind or a
continuing handler after deep calls: the VB5 runtime raising run-time error 453 for a Declare whose
entry point is missing (Worms), C++/SEH unwinds in the InstallShield 6 bootstrap and IKernel (GTA III),
MSVC `__except` blocks (`_global_unwind2` -> RtlUnwind).

### The uxtheme lines are not the cause

`uxtheme.dll` is the generated W21 stub DLL (`scripts/win32/upper_dlls.py ABSENT_DELAYED`), whose
entries return the documented no-theme answers and never raise: OpenThemeData NULL with
E_PROP_ID_UNSUPPORTED, GetWindowTheme NULL (last error kept), IsThemeActive FALSE, as Wine 10.0
`dlls/uxtheme/system.c` answers with themes off. `[win32] stub ...` is the once-per-export
diagnostic of `w32_shim_stub`. On H1 the IS6 bootstrap passes them and continues to its wizard.
Porting Wine's whole uxtheme (msstyles parsing, theme drawing) would not change an answer on a
system without visual styles; it was not done (see "Open" below for the lead).

## Decisions and sources

### D1. NtContinue/NtRaiseException/NtSetContextThread apply the named parts and never refuse

- Wine 10.0 `dlls/ntdll/unix/signal_i386.c` `NtSetContextThread` (NtContinue uses it): each part
  (`CONTEXT_INTEGER`, `CONTEXT_CONTROL`, `CONTEXT_SEGMENTS`, FLOATING_POINT, EXTENDED_REGISTERS)
  is copied only when its flag is set; debug registers only with `CONTEXT_DEBUG_REGISTERS`.
  <https://gitlab.winehq.org/wine/wine/-/blob/wine-10.0/dlls/ntdll/unix/signal_i386.c>
- Wine 10.0 `dlls/ntdll/signal_i386.c` `RtlCaptureContext`: `ContextFlags = 0x10007`, debug and
  extended fields untouched. <https://gitlab.winehq.org/wine/wine/-/blob/wine-10.0/dlls/ntdll/signal_i386.c>
- Microsoft, CONTEXT (x86) and SetThreadContext: "The ContextFlags member ... specifies which
  portions of the context are set"; the flags `CONTEXT_CONTROL`, `CONTEXT_INTEGER`,
  `CONTEXT_SEGMENTS`, `CONTEXT_FLOATING_POINT`, `CONTEXT_DEBUG_REGISTERS`,
  `CONTEXT_EXTENDED_REGISTERS`. <https://learn.microsoft.com/en-us/windows/win32/api/processthreadsapi/nf-processthreadsapi-setthreadcontext>,
  <https://learn.microsoft.com/en-us/windows/win32/api/winnt/ns-winnt-context>
- Windows sanitizes a user CONTEXT instead of refusing it: `EFLAGS_USER_SANITIZE` 0x3F4DD7 and the
  user RPL on selectors (ReactOS `KeContextToTrapFrame`, the documented NT model):
  <https://doxygen.reactos.org/d6/d69/ntoskrnl_2ke_2i386_2context_8c.html>.

Implementation (`src/kernel/proc/win32/context.c`):

- `w32_context_merge`: the parts the flags name, each requiring CONTEXT_i386 (0x10000); a FLOAT
  part without EXTENDED loads the legacy FNSAVE image (as before); debug fields always zero
  (`apc.c merge_context` moved here, now shared);
- `w32_context_sanitize`: forces `cs/ss/ds/es/gs/fs` to the flat user selectors, EFLAGS to the user
  bits (arithmetic, TF, DF, AC and now ID; IOPL, NT, RF, VM, VIF, VIP dropped; IF and bit 1 set),
  the x87/SSE reserved fields as before;
- `w32_context_apply` = merge over the live state + sanitize. Used by `w32_continue`
  (W32_CONTINUE), `w32_raise` (W32_RAISE, out of line so `w32_syscall`'s frame stays 1140 bytes)
  and `w32_context_call` (W32_CTX_SET).

EIP and ESP are no longer range- or permission-checked: Windows 98 on a non-PAE i686 has no
no-execute bit (heap thunks such as VB's are valid continuations; `PAGE_READWRITE` pages were not
`PROT_EXEC` in the old check), and a bad address faults in ring 3 when the thread runs
(`trap.c`: ring-3 faults go to `ua_fault`/`w32_fault` and are delivered as an access violation).
The kernel's own safety is unchanged: IRET can only load the flat selectors and a sanitized EFLAGS.

### D2. ntdll clears the debug fields of its own capture areas

`RtlRaiseException` and `RtlUnwind` (`context.S`) clear Dr0..Dr7 of their stack CONTEXT after
`RtlCaptureContext`. Handlers of the user-mode dispatch receive that CONTEXT; on Windows they get
one built from the trap frame with the thread's real (zero) debug registers. `RtlCaptureContext`
itself still writes only the named parts (Windows/Wine behaviour for a caller's buffer).

### D3. IMAGEHLP: Wine 10.0's path helpers

`sdk/win32/imagehlp/path.c` ports `SearchTreeForFile` (`do_searchW`, `SearchTreeForFileW`),
`MakeSureDirectoryPathExists`, `SymMatchFileName`, `FindExecutableImage(Ex)`,
`FindDebugInfoFile(Ex)` (Wine `dlls/dbghelp/path.c`), `ImagehlpApiVersion(Ex)` (`dbghelp.c`),
`ImageLoad`/`ImageUnload` (`dlls/imagehlp/access.c`) and `TouchFileTimes` (`imagehlp_main.c`), all
exports of Wine 10.0 `dlls/imagehlp/imagehlp.spec`.
<https://gitlab.winehq.org/wine/wine/-/blob/wine-10.0/dlls/dbghelp/path.c>,
<https://gitlab.winehq.org/wine/wine/-/blob/wine-10.0/dlls/imagehlp/imagehlp.spec>.
Microsoft: SearchTreeForFile <https://learn.microsoft.com/en-us/windows/win32/api/dbghelp/nf-dbghelp-searchtreeforfile>,
MakeSureDirectoryPathExists <https://learn.microsoft.com/en-us/windows/win32/api/dbghelp/nf-dbghelp-makesuredirectorypathexists>.

Changes to the upstream code: freestanding (no Wine headers/CRT), local string helpers,
ASCII/Latin-1 case folding instead of the CRT `towupper`/`toupper`, TRACE/FIXME removed, the
EnumDirTree callback path omitted (not an IMAGEHLP export). Upstream behaviour kept as is:
`SymMatchFileName` compares trailing characters, so `flash.ocx` also matches `SWFLASH.OCX`.

`FindFileInPath` and `FindFileInSearchPath` are `@ stub` in Wine 10.0 (no upstream
implementation): they stay absent, so `GetProcAddress` answers NULL and a VB Declare gets run-time
error 453 (which now continues, D1).

### D4. Missing exports listed in the trial log

- `KERNEL32!IsTNT`: stays absent (fx-wormsauto D3): not in the Windows 98 SE KERNEL32 table nor in
  Wine 10.0 `kernel32.spec`; OLEAUT32/MSVBVM50 probe it with GetProcAddress and take the normal path
  on NULL.
- `ole32!DllCanUnloadNow`: not exported by Wine 10.0 `dlls/ole32/ole32.spec`; looked up with
  GetProcAddress (H1: `lookup-miss ole32.dll DllCanUnloadNow`) and the NULL answer is handled.
  Not added.
- `VB5IT.DLL`: the Visual Basic 5 runtime's Italian resource satellite, installed only by the VB5
  Italian runtime; without it MSVBVM50 uses its built-in English strings. Not a defect.

## Audit: stubs that raise

- `w32_shim_stub` (typed W21 stubs, uxtheme and the other absent-DLL stubs): never raises.
- Delay-load failure hook (`kernel32/upper.c`): raises 0xC06D007E/0xC06D007F as Microsoft's
  delayimp helper does. Correct.
- Heap `HEAP_GENERATE_EXCEPTIONS`: raises STATUS_NO_MEMORY as documented. Correct.
- `w32_stub_hit` "nonreturning census stubs": raise STATUS_NOT_IMPLEMENTED (noncontinuable).
  The upd12f build has 513 of them (kernel32 316, user32 72, gdi32 42, advapi32 23, wsock32 20,
  crtdll 17, winmm 6, shell32 6, comctl32 4, ole32 3, version 2, comdlg32 1, lz32 1; from
  `build/apps/win32/generated/stubs.json`, `facades/stubs.json` and `*-coverage.json`). Each has
  no recorded Windows 98 failure convention: the Wine spec gives argument widths, not the return
  type, and 0 is success for LSTATUS/HRESULT/MMRESULT functions, so a blanket "return 0" would turn
  a failure into a success with unset outputs. None of them is on the two trial paths. Not
  converted in this lane (see "Open"). With D1, a program that catches the raise in `__except` and
  continues now survives it; before, the continue itself was refused.

## Tests

- `tests/host/win32/kernel_core_test.c` `test_context`: a 0x1000f CONTEXT with stack garbage in
  Dr0..Dr7 and the FXSAVE area is applied (debug fields zero), unflagged parts stay, a flags word
  without CONTEXT_i386 applies nothing, selectors and system EFLAGS bits are forced, ID kept, EIP/ESP
  kept; `test_spawn_exceptions`: a continue with a ring-0 selector and garbage debug fields resumes
  the thread instead of ending it with c000000d. The old `w32_context_validate` refused both.
- `tests/host/win32/adapter/seh_probe.c` test 7 (run by `test_loader` on H1, both PE targets, and by
  `test_wine` on Wine as oracle): after a 2 KiB dirty stack, the CONTEXT a raise hands to the handler
  has zero debug fields. Old `context.S`: `RESULT 702` on both targets (verified by restoring it).
- `tests/host/win32/test_imagehlp.py`: the ported functions over a host directory tree (ASan/UBSan),
  and the built `imagehlp.dll` exports the ported names and not the two upstream stubs. Fails on the
  old tree (no `path.c`, no exports).

## Real installers on H1 (production DLLs of this worktree)

- Worms Armageddon PreLoad (`D:\Setup.now.exe`, the owner's CD read in place): `lookup imagehlp.dll
  SearchTreeForFile` succeeds (no `missing-export`), the VB runtime walks `C:\WINDOWS`, shows
  `frmDetect` (428x178) and ends with exit 0 on the operator's OK. Before (upd12f builds): the
  continue after the missing export carried garbage debug fields (kernel: c000000d).
- InstallShield 6 (`is6-mdk2` census sample, the GTA III engine family; the GTA III disc is not on
  this host): `census is6-mdk2` = wait `product`, 73 s; `Setup.exe` exit 0 with dialogs and 9 frames,
  two `IKernel.exe` exit 0. Past the uxtheme lines and the IKernel wait where GTA III crashed.

## Host suites

`nice -n 19 python3 -B -m unittest tests.host.win32.<suite>`: test_kernel_core (7 OK), test_loader (18 OK),
test_imagehlp (2 OK), test_instengines (1 OK), test_stubs (4 OK), test_w32exports (10 OK, 1 skipped),
test_win16_kernel (2 OK), test_wine (2 OK), test_kernel_loader by case (builtin store, shipped
programs, payload rules, DirectSetup store, runtime services, kernel32 search: OK). Failures that
were already on base 9b3b5e25f in files this change does not touch: test_teb_layout (H1 TEB
allocation string) and test_kernel32 `test_fx_exitproc_peers_terminated_before_process_detach`
(the test program does not link: `w32_delay_import`).

## Open (lead decisions)

1. Converting the 513 nonreturning census stubs into typed failures needs each function's
   Windows 98 failure value (return type from Wine's headers or Microsoft's documentation); proposed
   as its own directive.
2. Porting Wine's full uxtheme was requested; it would not change any answer without visual
   styles (above). Not done.
3. Loader precedence: Windows 98 loads `imagehlp.dll` from the application directory before SYSTEM
   (the Worms CD ships its own IMAGEHLP.DLL); CiukiOS binds the builtin. With D3 the builtin has the
   function, so the program works either way; the precedence rule itself was not changed.
