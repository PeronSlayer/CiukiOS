# fx-gap61 G1 Win32 core, round 4 (lane w32r4)

Written 2026-11-20 (date checked), worktree `wt/w32r4`. Host evidence only: no QEMU, image build or hardware
run. Rows W32-2, W32-3, W32-4, MM-10 of `docs/directives/fx-gap61.md`. This is Windows 95/98 user-mode
behaviour inside a Win32 process, not NT NTVDM. Per-item records of this round:

- `fx-gap61-w32r4-ports.md`: USER32, GDI32 and WINMM functions that Windows 98 and Wine 10.0 both implement,
  ported from Wine (the list of `fx-gap61-w32exports.md` "Remaining" and the further names found in the same
  check).
- `fx-gap61-w32r4-notify.md`: change notifications on network shares, CD-ROM drives and NTFS volumes.
- `fx-gap61-w32r4-comio.md`: real overlapped COM ReadFile/WriteFile.
- This record: the three lead decisions on round 3 and the per-function pass over the nonreturning stubs.

## 1. Lead decisions on round 3

### 1.1 riched20 `richole` stall: bounded deactivation

Cause. `DestroyWindow` of the active window calls `SetActiveWindow(0)`, which sends `DESK_V3_ACTIVATE` with an
all-zero payload. `u32_wire_token` (`sdk/win32/user32/desktop.c`) treated every `DESK_V3_ACTIVATE` as a
mode request (fx-hlmode `b205042aa`) and waited for the answer with no time limit while the window existed;
a deactivation the desktop never answered blocked `DestroyWindow` (Wine's `richole` unit, `release_interfaces`).

Decision applied: fx-hlmode's reason for the unbounded wait is "Activation can itself revoke a previous
full-screen owner" (`docs/validation/fx-hlmode.md`). Only an activation (focused != 0) keeps the definitive-answer
wait; a deactivation grants nothing to its caller and uses USER's ordinary two-second bound, as Windows never
blocks `DestroyWindow` on another window's activation. A second defect of the same class surfaced with the bound:
`SetActiveWindow(0)` returned early on any wire failure, so after the timeout the thread's active window stayed
the destroyed one. A deactivation that timed out (1460) was still delivered, so the thread's state now follows
it (`sdk/win32/user32/input.c`). Other wire failures keep the old early return.

Test: `tests/host/win32/user32/deactivate_test.inc` (run by `test_production_user32`): the fake desktop
leaves the deactivation unanswered and answers it after 10 s; `DestroyWindow` must return in [2 s, 10 s),
leave no active window, and a later activation still succeeds at once. On the old code the check
`elapsed >= 2000 && elapsed < deactivate_late_ms` fails (the unbounded wait returns at the 10 s late answer).

### 1.2 comctl32 `allocations=4`

Measured with the adapter's allocation service instrumented (a scratch copy, not committed), H1 run of
`comctl32.dll`: the four live host allocations at exit were the two KERNEL32 command-line buffers the test
documents (`GetCommandLineA/W`, msvcrt attach) and a heap made by `gdi32.dll+0x6e4c`: `gdi_heap()` in
`sdk/win32/gdi32/objects.c` (the fx-hlplay private GDI heap, 440-byte header + 4 KiB segment). GDI32's
`FreeLibrary` detach (`GdiDllMain`, lpReserved NULL) frees every object through `w32_gdi_process_exit` but
never destroyed the heap. That is a leak: a program that loads and frees GDI32 dynamically (any DLL chain that
reaches comctl32, comdlg32, oledlg, msi) keeps it. Fixed: `gdi_heap_release()` destroys the heap after
`w32_gdi_process_exit` on the FreeLibrary path and resets the one-time choice, so a later load makes a new
heap. The process-termination path (lpReserved non-NULL) still frees nothing (Microsoft Learn, DllMain). The
bound `allocations=[02]` is unchanged. After the fix comctl32, comdlg32, oledlg and msi report `allocations=2`.
The existing H1 subtest `test_h1_dllmain_attach_detach_of_each_reused_dll` is the regression test (4 subtests
failed before).

Also found and fixed in the same suite: dplayx's DllMain failed under H1 (1114). Commit `9b8eeb656`
(fx-instengines2) made KERNEL32 send the page protection alone in the section record (SEC_COMMIT is the
section kind), correctly, but the H1 shared-section model (`tests/host/win32/wine/h1_shared.h`) still required
`PAGE_READWRITE | SEC_COMMIT` and answered ENOSYS. The model and its unit test now take `PAGE_READWRITE`.

### 1.3 SystemFunction036 (RtlGenRandom)

`sdk/win32/advapi32/security.c`: the bytes come from the kernel entropy service `CIUKI_SYS_GETENTROPY` (91;
at most 256 bytes per call, edx 0, -EAGAIN while the pool is unseeded), written by the kernel straight into the
caller's buffer, as the CryptoAPI provider already does (patch 0043). Ported from Wine 10.0
`dlls/advapi32/crypt.c` `SystemFunction036`: chunks of the service's maximum, FALSE with NTE_FAIL
(0x80090020) on failure. Not ported: Wine's 256-byte process buffer (no random bytes are kept in the process).
An unseeded pool is retried for at most 2000 x 1 ms (the logon that starts Win32 programs already waits for the
seed). The SplitMix64/TSC generator is gone. Test: `registry_test.c` `upper_security` (a 600-byte request is
three kernel calls of at most 256 into the caller's buffer; three unseeded answers are waited; a persistent
-EAGAIN or -EIO is FALSE with NTE_FAIL; NULL with a length is NTE_FAIL). On the old code `entropy_calls == 3`
fails.

## 2. Nonreturning stubs: per-function pass

### 2.1 Inventory

The counts in the directive (KERNEL32 316, USER32 72, GDI32 42) add the generated census placeholders
(`build/apps/win32/generated/*.c`) to the authored DLLs' remainders. The placeholders of KERNEL32, USER32 and
GDI32 are replaced by the authored DLLs, and those of COMCTL32, COMDLG32, OLE32 and SHELL32 by the Wine upper
modules (`upper_dlls.census_placeholder`); they are not in the image. The stubs a program can reach are the
remainders the DLL builders link: before this pass 153 nonreturning stubs (KERNEL32 116, USER32 18, GDI32 15,
WINMM 3, ADVAPI32 1); the rest of every remainder already returned its Windows 98 failure value with
SetLastError(120). After: 92 (KERNEL32 61, USER32 18, GDI32 9, WINMM 3, ADVAPI32 1), each with a recorded
reason; the ports lane moved further USER32/GDI32/WINMM names from typed stubs to implementations.

Sources: Geoff Chappell, KERNEL32 functions and ordinals
(https://www.geoffchappell.com/studies/windows/win32/kernel32/api/index.htm,
.../kernel32/history/ords410.htm): every name below is "4.0 to 4.90 (Windows only)" or "4.10 and 4.90" and none
is marked documented, except `GetBinaryType` (documented) and `SetMessageWaitingIndicator` (4.10 and higher).
Wine 10.0 (`config/wine-pin.json`): `dlls/kernel32/kernel32.spec`, `dlls/krnl386.exe16/{thunk.c,vxd.c,
wowthunk.c,global.c,ne_module.c,file.c}`, `dlls/gdi32/dc.c`, `dlls/gdi32/gdi32.spec`. Microsoft Learn:
WOWCallback16Ex (WCB16_MAX_CBARGS), DllMain; wingdi.h for the ICM prototypes.

### 2.2 Ported or given a return (61)

| DLL | Function | Windows 98 result / behaviour now | Source |
| --- | --- | --- | --- |
| kernel32 | TlsAllocInternal, TlsFreeInternal | alias of TlsAlloc, TlsFree | Wine kernel32.spec `-import` |
| kernel32 | GetBinaryType | alias of GetBinaryTypeA (implemented) | Wine kernel32.spec, Chappell "documented" |
| kernel32 | UnMapLSFixArray | alias of UnMapSLFixArray (Chappell's spelling of the same entry) | fx-gap61-w32exports.md |
| kernel32 | k32LoadStringA, k32wvsprintfA, k32wsprintfA (WINAPIV) | USER32's LoadStringA/wvsprintfA, found at run time; 0 when USER32 cannot load | krnl386 thunk.c |
| kernel32 | CommonUnimpStub (register ABI) | ECX bits 4-7: 15 -1, 14 120, 13 50, 1 1, else 0; removes ECX&15 DWORDs | krnl386 thunk.c |
| kernel32 | VxDCall0..VxDCall8 (register ABI) | EAX 0xffffffff, removes the service DWORD (no VxD service module loaded) | krnl386 vxd.c `__regs_VxDCall` |
| kernel32 | LogApiThkLSF, LogApiThkSL, LogCBThkSL | `ret 4`, every register kept | krnl386 thunk.c |
| kernel32 | MapHInstLS, MapHInstLS_PN, MapHInstSL, MapHInstSL_PN | EAX through MapHModuleLS/SL | krnl386 ne_module.c |
| kernel32 | MapHModuleLS, MapHModuleSL (were FALSE/120) | 16-bit handle maps to itself; Win32 module 0 + 120 | krnl386 ne_module.c |
| kernel32 | FT_PrologPrime, QT_ThunkPrime | write the FT_Prolog/QT_Thunk relay stub, jump to it | krnl386 thunk.c |
| kernel32 | W32S_BackTo32 | call the return address with ten DWORDs, EAX result | krnl386 thunk.c |
| kernel32 | SSCall (WINAPIV) | call FUN with NR/4 DWORDs | krnl386 thunk.c |
| kernel32 | AllocMappedBuffer, FreeMappedBuffer (EDI) | GlobalAlloc + MapLS; EAX = EDI = 0 when MapLS fails (no Win16 side) | krnl386 thunk.c |
| kernel32 | K32WOWCallback16Ex, K32WOWCallback16 | through the Win16 provider (thunk.c); > 16 bytes or WCB16_REGS 87; no provider FALSE + 120 | krnl386 wowthunk.c, Microsoft Learn WOWCallback16Ex |
| kernel32 | K32WOWYield16, K32WOWDirectedYield16 | Sleep(0) (no Win16 task in a Win32 process) | krnl386 wowthunk.c |
| kernel32 | K32WOWGetVDMPointerUnfix | nothing | krnl386 wowthunk.c |
| kernel32 | K32WOWGetDescriptor | GetThreadSelectorEntry's result: FALSE + 120 | krnl386 wowthunk.c |
| kernel32 | GlobalFree16, K32WOWGlobalFree16 | the handle (failure) + 120; 0 for 0 | krnl386 global.c invalid-handle path |
| kernel32 | GlobalUnfix16, FreeLibrary16 | nothing | krnl386 global.c, ne_module.c |
| kernel32 | K32WOWGlobalUnlockFree16 | FALSE + 120 | krnl386 wowthunk.c |
| kernel32 | ThunkInitSL | nothing (thunk buffer not found) | krnl386 thunk.c |
| kernel32 | AllocSLCallback, FreeSLCallback | 0 + 120; nothing | krnl386 thunk.c (needs a 16-bit entry point) |
| kernel32 | PK16FNF | empty name (Wine writes a placeholder name) | krnl386 thunk.c |
| kernel32 | HouseCleanLogicallyDeadHandles | nothing | krnl386 thunk.c |
| kernel32 | DisposeLZ32Handle | CloseHandle of a non-standard HFILE (a CiukiOS HFILE is its Win32 handle) | krnl386 file.c |
| kernel32 | TerminateThreadEx (ord. 100) | TerminateThread(h, code); Wine returns TRUE without acting | krnl386 thunk.c `_KERNEL32_100` |
| kernel32 | RefreshDaylightInformation (ord. 99) | 1 | krnl386 thunk.c `_KERNEL32_99` |
| kernel32 | K32_RtlNtStatusToDosError | NTDLL RtlNtStatusToDosError | name |
| kernel32 | K32_NtCreateFile | STATUS_NOT_IMPLEMENTED (0xc0000002) returned, handle 0, IOSB status | wdm.h NtCreateFile (11 arguments) |
| kernel32 | _DebugOut, _DebugPrintf, dprintf (WINAPIV) | 0 (the retail Windows 98 KERNEL32 prints nothing) | Wine `stub`; caller-cleaned |
| kernel32 | SetMessageWaitingIndicator | FALSE + 120 | winbase.h (HANDLE, ULONG) |
| gdi32 | pfnSelectPalette, pfnRealizePalette | data exports: pointers to SelectPalette/RealizePalette (were code stubs) | Wine gdi32.spec `extern`, dc.c |
| gdi32 | CheckColorsInGamut, ColorCorrectPalette, ColorMatchToTarget | FALSE + 120 | wingdi.h |
| gdi32 | GetFontResourceInfo | FALSE + 120 (4 arguments, Wine GetFontResourceInfoW shape) | Wine gdi32.spec |

### 2.3 Still nonreturning (92) and why

`scripts/win32/win98_exports.UNTYPED` lists each with one of these reasons; a returning stdcall stub must remove
exactly its arguments, and a wrong width corrupts the caller's stack, which is worse than one diagnostic and
STATUS_NOT_IMPLEMENTED. Wine 10.0 raises EXCEPTION_WINE_STUB for its own `stub` entries (the same class).

- `wine-stub` (35): KERNEL32 ThunkTheTemplateHandle, GDIReallyCares, IsThreadId, Alloc/FreeLSCallback,
  Get{LS,SL}CallbackTarget/Template, Is{LS,SL}Callback, CloseSystemHandle, CreateKernelThread, GetProductName,
  HeapSetFlags, NotifyNLSUserCache, RegisterSysMsgHandler, SetDaylightFlag, QueryNumberOfEventLogRecords,
  QueryOldestEventLogRecord; USER32 ClientThreadConnect, PlaySoundEvent, RegisterNetworkCapabilities,
  WNDPROC_CALLBACK; GDI32 ByeByeGDI, DeviceCapabilitiesEx(A/W), GdiPlayDCScript, GdiPlayJournal, GdiPlayScript,
  SetFontEnumeration, gdiPlaySpoolStream; WINMM mmioInstallIOProc16; ADVAPI32 RegRemapPreDefKey.
- `no-source` (53): Windows 9x internals that Wine does not have and nobody publishes a prototype for: KERNEL32
  ordinals 101-122 (BoostFileCache, TlsAllocGlobal/TlsFreeGlobal, RPCHACKORAMA, the private string helpers
  lstrtolW ... k32towupper, GetCryptApiExponentValue, ThunkConnect32NonLocking, SetTaskmonControl),
  ResetNLSUserInfoCache, SignalSysMsgHandlers, Callback4..Callback64; USER32 GetNextQueueWindow,
  HasSystemSleepStarted, InitSharedTable, InitTask, ModifyAccess, SetDesktopBitmap, SetWindowFullScreenState,
  SysErrorBox, UserIsSystemResumeAutomatic, UserSetDeviceHoldState, UserTickleTimer, WinOldAppHackoMatic,
  YieldTask, _SetProcessDefaultLayout.
- `win16-regs` (2): Common32ThkLS, OT_32ThkLSF. Wine runs them through WCB16_REGS with a full register context
  and cleans the caller's frame from the 16-bit EBX/ESP; the CiukiOS Win16 provider call
  (`w32/win16_thunk.h`) returns EAX/ECX/EDX and the popped bytes only. Porting them needs a provider extension
  (a decision for the Win16 contract).
- `thunk-data` (2): WINMM winmmf_ThunkData32, winmmsl_ThunkData32 are the flat-thunk data blocks of the 16-bit
  MMSYSTEM.DLL, not functions; no program calls them.

## 3. Guard and tests

- `tests/host/win32/test_w32r4_stubs.py`: every convention-None obligation has a reason, and the built
  remainders trap on exactly the `UNTYPED` names (92) and never on a name ported here. On the old tree the
  module has no `UNTYPED` table and the census counts 153.
- `tests/host/win32/kernel32_w9xint_test.c` (`test_kernel32 ... test_fx_gap61_w32r4_windows9x_internals`, -m32,
  ASan/UBSan): the register entry points and WINAPIV functions run as i386 code with stack and register checks;
  the WOW callbacks through a provider model. On the old tree it does not link (none of the functions existed).
- The three decision tests of section 1.

## 4. Remaining

See `build/codex/w32r4-report.md` section "What remains".
