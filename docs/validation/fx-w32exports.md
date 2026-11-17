# fx-w32exports: Windows 98 SE export coverage of the system DLLs

Trial update upd7 (2026-11-17): the Worms Armageddon CD autorun `Setup.now.exe` was refused with
`[win32] refuse missing-export ... module=KERNEL32.dll:FlushInstructionCache error=127`. `Setup.now.exe`
is a Visual Basic 5 program; the refusal comes from the VB5 runtime `MSVBVM50.DLL` the CD ships next to it,
which imports `KERNEL32!FlushInstructionCache` and five USER32 functions (`AttachThreadInput`,
`DdeAbandonTransaction`, `DdePostAdvise`, `DdeQueryConvInfo`, `DdeSetUserHandle`) that CiukiOS did not
export either. The loader (`sdk/win32/ldr/loader.c`) refuses a whole program on the first import its
system DLLs lack, so every missing export of a Windows 98 DLL is a whole class of unloadable programs.

## Sources

- Windows 98 SE export sets. Geoff Chappell's version tables give every export of every known release:
  KERNEL32 <https://www.geoffchappell.com/studies/windows/win32/kernel32/api/index.htm> (version 4.10 is
  Windows 98 and SE), the ordinal-only exports of 4.10
  <https://www.geoffchappell.com/studies/windows/win32/kernel32/history/ords410.htm>, ADVAPI32
  <https://www.geoffchappell.com/studies/windows/win32/advapi32/api/index.htm> (4.80 on Windows 98 SE),
  SHELL32/SHLWAPI/COMCTL32 <https://www.geoffchappell.com/studies/windows/shell/shell32/api/index.htm>,
  `.../shell/shlwapi/api/`, `.../shell/comctl32/api/` (Windows 98 SE: SHELL32 4.72, SHLWAPI 5.00,
  COMCTL32 5.81). Retrieved 2026-11-17. The derived name lists (names and ordinals only) are frozen in
  `config/win98-exports.json`; the pages themselves are not stored.
  Reading rule (`scripts/win32/export_inventory.py in_windows_line`): "A and higher", "A to B", "A only",
  "A and B" on the Windows line; segments marked "(NT ...)" or "NT only" do not count; "A from <release>,
  and higher" starts inside version A, so a later Windows version is included (CryptoAPI is "4.0 from
  Windows NT 4.0, and higher" in ADVAPI32 and therefore present in 4.80).
- Wine 10.0 export lists: the pinned `.spec` files in `tests/host/win32/wine_specs/dlls` (tag `wine-10.0`,
  commit `b073859675060c9211fcbccfd90e4e87520dc2c2`), for names, i386 stack widths and the fixed ordinals,
  in particular `dlls/kernel32/kernel32.spec` 1-100 ("win95 dlls import kernel32.dll by ordinal").
- Behaviour: the Microsoft Learn reference of each function, and Wine 10.0 sources
  (`build/external/wine-10.0`): `dlls/krnl386.exe16/syslevel.c` (Win16Lock, `_EnterSysLevel`),
  `dlls/kernel32/file.c` (`OpenVxDHandle`), `dlls/kernel32/process.c` (`RegisterServiceProcess`,
  `ConvertToGlobalHandle`), `dlls/kernel32/sync.c` (`MakeCriticalSectionGlobal`,
  `ReinitializeCriticalSection`), `dlls/ntdll/large_int.c`, `dlls/gdi32/objects.c` (`SetObjectOwner`),
  `dlls/advapi32/security.c` (trustees, `MapGenericMask`), `dlls/winmm/winmm.c`, `waveform.c`,
  `joystick.c`, `playsound.c`, `winmm.rc` (aux devices, mixer caps, error texts).
  Microsoft Learn: FlushInstructionCache
  <https://learn.microsoft.com/en-us/windows/win32/api/processthreadsapi/nf-processthreadsapi-flushinstructioncache>,
  atom tables <https://learn.microsoft.com/en-us/windows/win32/dataxchg/about-atom-tables>, SetFileApisToOEM
  <https://learn.microsoft.com/en-us/windows/win32/api/fileapi/nf-fileapi-setfileapistooem>,
  mmioWrite/mmioCreateChunk/mmioAscend
  <https://learn.microsoft.com/en-us/windows/win32/api/mmiscapi/nf-mmiscapi-mmiocreatechunk>, COMMPROP
  <https://learn.microsoft.com/en-us/windows/win32/api/winbase/ns-winbase-commprop>, MapGenericMask
  <https://learn.microsoft.com/en-us/windows/win32/api/securitybaseapi/nf-securitybaseapi-mapgenericmask>,
  SetThreadExecutionState
  <https://learn.microsoft.com/en-us/windows/win32/api/winbase/nf-winbase-setthreadexecutionstate>.
- Importers used to rank the work (metadata only, read in place, never copied): every PE of the current
  canonical image and the private media (the Worms Armageddon CD including its VB5 runtime, IE 4/5
  redistributable and DirectX 6 runtime; the acceptance installers of `build/downloads/win32` with their
  DirectX 2/3/5 runtimes; the play titles). DirectX 5 `DSETUP.DLL` export ordinals and stack widths were
  read from its export directory and `ret n` instructions.

This is Windows 95/98 user-mode KERNEL32/USER32 behaviour inside a Win32 process, not NT NTVDM.

## Decisions

1. **Obligation = the Windows 98 SE export set, not the Wine superset.** A program written for
   Windows 98 can only import what Windows 98 exports; adding NT-only names as failing stubs would turn
   "absent" into "present but failing" for programs that probe with `GetProcAddress`
   (`InitializeCriticalSectionAndSpinCount`, DPI and layered-window probes) and break their fallbacks.
   Names outside the Windows 98 set are added only when a real importer needs them.
2. **Classes** (`scripts/win32/win98_exports.py`, one table per DLL):
   - *trivial on x86 / Windows 98 semantics*, implemented: `FlushInstructionCache` (TRUE; x86 fetch is
     coherent, Wine does nothing on i386), `IsDebuggerPresent`, `AreFileApisANSI`/`SetFileApisTo*`,
     `GetConsoleCP`/`GetConsoleOutputCP` (OEM code page), `GetErrorMode`, `ConvertToGlobalHandle` and
     `OpenVxDHandle` (identity, as Wine), `MakeCriticalSectionGlobal`, `Reinitialize`/`UninitializeCriticalSection`,
     `RegisterServiceProcess`, `GetProcessHeaps`, shutdown parameters, `SetThreadExecutionState`,
     `GetSystemTimeAdjustment`, `GetDaylightFlag`, profile user mapping, `InterlockedExchangeAdd`,
     `SetCriticalSectionSpinCount`, the `lstr*`/`IsBadHuge*Ptr` aliases, the K32 large-integer
     arithmetic and `k32CharToOem*` ordinals, the Win16Lock system level (`GetpWin16Lock`,
     `_EnterSysLevel`, `_LeaveSysLevel`, `_ConfirmSysLevel`, `ReleaseThunkLock`, `RestoreThunkLock`),
     GDI `SetObjectOwner`, the ADVAPI32 trustee builders and `MapGenericMask`, WINMM aux devices (none),
     `mixerGetDevCaps`, `joyConfigChanged`, `mmsystemGetVersion`, the waveOut error texts (the MIDI
     ones are fx-wormsw16's `midi.c`, kept as the single implementation after the merge), the
     Windows 9x DirectDraw HAL/heap exports (allocation fails, release is a no-op), DirectX 5 DSETUP.
   - *real implementations* where importers need them: local atoms (`AddAtom`/`FindAtom`/`GetAtomName`/
     `DeleteAtom`), `OpenMutexA/W` (was a trapping stub), `OpenWaitableTimerA/W`,
     `EnumResourceTypes`/`EnumResourceLanguages`, `VirtualQueryEx`/`VirtualProtectEx` on the own
     process, `CreateDirectoryEx`, the wide profile functions, `GetCommProperties`, `FatalAppExitA/W`,
     `FatalExit`, `DosFileHandleToWin32Handle`; MMIO writing (`mmioOpen` with `MMIO_WRITE`/
     `MMIO_READWRITE`/`MMIO_CREATE`, `mmioWrite`, `mmioCreateChunk`, size patch and pad on `mmioAscend`),
     which RollerCoaster Tycoon needs for its saves; on a read-only handle the calls fail as in Wine
     10.0 `dlls/winmm/mmio.c` (`mmioWrite` -1, 0 bytes succeed; `mmioCreateChunk` sets ckid,
     dwDataOffset and MMIO_DIRTY, keeps the position and returns MMIOERR_CANNOTWRITE 262), which is
     the behaviour fx-wormsw16's Win16 MMSYSTEM.1213/1225 bindings assert. This replaced fx-wormsw16's
     read-only-only `mmioWrite`/`mmioCreateChunk` in the merge.
   - *stub with the correct error*: what Windows 98 exports without implementing it (NT security, event
     log, services, tape, backup, debug, completion ports, `GetProcessTimes`, `SetThreadAffinityMask`,
     `CopyFileEx`, `FindFirstFileEx`, ...) or what needs a service CiukiOS lacks (CryptoAPI provider,
     NLS enumerations, mailslots, change notifications): `SetLastError(ERROR_CALL_NOT_IMPLEMENTED)` and the
     documented failure value (FALSE/NULL/0, `INVALID_HANDLE_VALUE`/-1, the error code itself for
     DWORD-error APIs, `MMSYSERR_NOTSUPPORTED`). The stubs come from the existing W21 generator
     (`stub_signatures.body`); `win98_exports` supplies the convention, `ABI` the stack width where Wine
     has none.
   - *no failure value* (VxD calls, 16-bit thunks, Win32s helpers, void APIs): exported so that the
     importer loads; a call stops with `STATUS_NOT_IMPLEMENTED` and one diagnostic, as before.
3. **Ordinals.** The 120 Windows 95/98 KERNEL32 ordinal-only exports are exported `NONAME` at their
   ordinals (1-122). Before, lld numbered KERNEL32 alphabetically, so DirectX 2-5 `DDRAW.DLL`/`DSOUND.DLL`
   importing `#93`/`#97`/`#98` (`GetpWin16Lock`, `_EnterSysLevel`, `_LeaveSysLevel`) were silently bound to
   `FindActCtxSectionGuid`, `FindFirstFileW` and `FindNextFileA`. DSETUP/DSETUP32 export the DirectX 5
   table at its ordinals (DSETUP32 imports 7, 12, 13, 14).
4. **Guard.** `scripts/win32/import_closure.py` binds every static and delay import of every PE of an
   image and of extracted media as the loader does (builtins always to the system copy, other DLLs
   application-local first), follows forwarders and checks ordinal identity against the Wine/Windows 98
   pins. `tests/host/win32/test_w32exports.py ImageGuard` fails on any unresolved import of a supported
   DLL. A DLL that neither CiukiOS nor the program ships is reported as `missing-dll`, not as an export
   defect.
5. USER32, GDI32, WINMM and the smaller DLLs have no published Windows 98 SE export table; their
   obligations are the importer-proven names (VB5 runtime, IE 4/5 SHDOCVW, DirectX 6 runtime, RCT,
   Unreal, DirectInput 5). Their remaining gap against Wine is listed below and needs a
   `dumpbin /exports` of the Windows 98 SE files before it can be classified exactly.

## Results

Closure over the current canonical image (`wt/beta-img53L`, 2026-11-17 17:06) plus the private media,
before and after (after = the DLLs rebuilt from this tree overriding the image copies):

| | PEs | imports checked | unresolved imports of supported DLLs | distinct names |
| --- | ---: | ---: | ---: | ---: |
| before | 611 | 38605 | 271 (94 importing PEs) | 70 |
| after | 621 | 38837 | 0 | 0 |

Before, by DLL (rows / distinct names): kernel32 75/17 (3 of them wrong ordinal bindings), ddraw 140/15,
dsetup 18/6, crypt32 10/10, advapi32 8/8, user32 7/7, winmm 9/6, gdi32 4/1.

Export inventory (`export_inventory.py`):

| DLL | exports before -> after | missing vs Windows 98 SE | missing vs Wine 10.0 (named) | ordinal issues vs pins |
| --- | ---: | ---: | ---: | ---: |
| kernel32 | 565 -> 931 | 246 named + 120 ordinal-only -> 0 | 832 -> 607 | 96 -> 0 |
| advapi32 | 107 -> 321 | 214 -> 0 | 476 -> 291 | 0 |
| user32 | 560 -> 574 | no table | 285 -> 271 | 2 -> 2 (Windows 8 ordinals) |
| gdi32 | 375 -> 376 | no table | 228 -> 227 | 0 |
| winmm | 152 -> 175 | no table | 50 -> 27 | 0 |
| ddraw | 11 -> 31 | no table | 21 -> 5 | 0 |
| dsetup/dsetup32 | 4 -> 15 | DirectX 5 table complete | no Wine spec | DX5 ordinals pinned |
| crypt32 (W21 stub DLL) | 5 -> 15 | not a Windows 98 core DLL | 241 -> 231 | 0 |
| shell32, shlwapi, comctl32 (Wine) | unchanged | 4, 0, 1 (Win9x internals: `SHExitWindowsEx`, three unnamed SHELL32 ordinals, `Cctl1632_ThunkData32`) | 0 | 0 |

The remaining Wine-only names of kernel32/advapi32 are post-Windows 98 APIs (decision 1). The Wine-built
DLLs (ole32, oleaut32, msvcrt, comdlg32, setupapi, ...) export their full Wine spec.

## Open

- USER32/GDI32/WINMM/MPR/IMM32/WSOCK32 Windows 98 SE tables (decision 5).
- Real CryptoAPI (Microsoft Base Cryptographic Provider), change notifications, mailslots, NLS
  enumerations, `PurgeComm`/`WaitCommEvent` (no kernel COM purge/wait operation yet): stubs now.
- Dynamic imports (`GetProcAddress`) are outside a static closure; the stubs' one-time diagnostics name
  them at run time.
