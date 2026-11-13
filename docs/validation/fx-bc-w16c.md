# fx-bc-w16c: Win16 Win386 connector, undefined dynalinks and DPMI descriptors

Directive: `docs/directives/fx-bc-round7.md`, lane `w16c` (row W32-7).
Date checked with `date -Iseconds`: 2026-11-11T15:29+01:00. Base `a7775d5e7`.
Host tests only; no QEMU, image build or commit was made by this lane.

## Scope delivered in this round

Watcom Win386 programs now run on the production Win16 host as Windows 98 runs
them. A Win386 program is an NE executable: the 16-bit supervisor
`win386.ext`, which `wbind` binds in front of a 32-bit Phar Lap REX image
(`MQ` signature, at the offset stored in the MZ header at 38h). The
supervisor reads its own module file, allocates one DPMI linear block, builds
flat 32-bit code/data/stack selectors and a cache of 16-bit alias selectors,
relocates the REX image and calls its entry. The 32-bit code calls Windows
through the supervisor's 16-bit glue and is called back through the
supervisor's 16-bit window-procedure thunks. Two fixtures run end to end on
the production host, USER and GDI:

| Fixture | Source | Result |
| --- | --- | --- |
| `w386demo` | authored, `tests/host/win16/apps/w386demo.c` | exit 43 (command line `/w386` matched), `C:\W386.TXT` = `/w386\|10\|C:\WINDOWS` written through the supervisor's 32-bit INT 21h path |
| `generic` | Open Watcom 1.9 sample `samples/win/generic` (freely redistributable, built with its makefile options) | window created by the 32-bit window procedure, menu command `MENU_CMDSTR` shows `Command string was "woof386"` (`sprintf %Fs` on the far command line), WM_CLOSE, PostQuitMessage, exit 0 |

Both images are built at test time from the pinned Open Watcom 1.9 installer
(`build/downloads/openwatcom/open-watcom-c-linux-1.9`, SHA-256
`f7484be27eb70028010303fc16bb2acc5a785679567a568b940c28190ddbf3f3`); no
binary is committed. The supervisor source read for every decision is the
matching pinned source archive `open_watcom_1.9.0-src.tar.bz2` (SHA-256
`6d303327988ee2dda60cfabebf3f45a9758aee4da117d41cf3153fccb7e5e4bf`),
`bld/win386/{c,asm,h}`, cross-checked with upstream
[open-watcom-v2 `bld/win386`](https://github.com/open-watcom/open-watcom-v2/tree/master/bld/win386)
at commit `486765481b7c`.

## Defects found and fixed (whole classes)

Each defect was found by running the real supervisor; each fix covers the
class, not the single call site.

1. **Unresolved imports refused the load.** The supervisor imports about 700
   Windows 3.1 entries (all of KERNEL/USER/GDI it wraps for 32-bit callers).
   Windows 3.x/9x load such a module and bind each import that nothing
   exports to the handler that reports "Call to Undefined Dynalink" when it is
   called: [The Old New Thing, 2006-07-17](https://devblogs.microsoft.com/oldnewthing/20060717-00/?p=30503)
   ("the loader wrote the address of a function that displayed the 'Call to
   Undefined Dynalink' fatal error dialog"),
   [KB Q96336](https://techshelps.github.io/MSDN/KB/Source/zMiscellaneous/Q96336.htm)
   (the error occurs while *working within* a program with an older DLL), and
   [KB Q94952](https://ftp.zx.net.nz/pub/archive/ftp.microsoft.com/MISC/KB/en-us/94/952.HTM)
   (a name lookup that fails gives the dynalink error; an invalid export
   ordinal is a separate unrecoverable error). Wine 10.0
   `krnl386.exe16/ne_segment.c` also loads and patches `0xdeadbeef`; that
   dummy address is **not** adopted. Decision: a loader-wide policy
   `W16_LDR_UNDEFINED_DYNALINK` (set by the production host, off for the
   census/parser default) binds an import of a builtin module that the table
   lacks, or a *name* a loaded NE DLL does not export, to a dedicated stub
   (`w16_stubs_bind_undefined`, one per importing binding and ordinal, no
   export entry). Calling it ends the task with the named fault
   `win16-undefined-dynalink`; the trace names the module and ordinal. An
   invalid ordinal of a loaded NE DLL stays the `import-unresolved` load
   refusal. This amends contract §5.1 ("Missing imports fail loading") and
   F8 for the production host only.
2. **Missing system driver modules.** Windows 3.x/9x sessions always have
   `SOUND.DRV` and `KEYBOARD.DRV` loaded; the supervisor imports both. Both
   are now builtins (ordinals and argument words from Wine 10.0
   `sound.drv16.spec`/`keyboard.drv16.spec`, ABI facts only). SOUND:
   `OpenSound` returns S_SERDVNA (-1, device not available, the Windows 3.1
   SDK result when no driver owns the voice device; Wine's `sound.c` returns
   the same), queue calls are successful no-ops, `DoBeep` calls
   `MessageBeep`. KEYBOARD: the documented API ordinals 4–6 and 128–135
   (ToAscii, AnsiToOem/OemToAnsi and the Buff forms, OemKeyScan, VkKeyScan,
   GetKeyboardType, MapVirtualKey, GetKBCodePage, GetKeyNameText) call the
   native USER/KERNEL equivalents on bounded host copies. The driver
   interface ordinals (Inquire, Enable, Disable, SetSpeed) are USER-private
   and stay undefined dynalinks.
3. **The descriptor SET rule refused DPMI descriptors Windows accepts.** The
   P1 rule required the whole extent of a descriptor to be mapped. The
   supervisor presets a cache of 16-bit alias selectors with a 64 KiB limit
   (`windpmi.c`, `InitSelectorCache`) and moves their bases over the tail of
   its linear block, and it maps its heap through one flat page-granular
   selector (`InitFlatAddrSpace(BaseAddr, 0)` with `FLAT 1`). Windows DPMI
   never checks a limit against backing memory, and Windows itself gives each
   tile of a huge block the remaining size (Wine `selector.c`, already cited
   by the contract). Decision (`desc16.h`, shared by the kernel and the mock):
   the window rule is unchanged; only the page holding the first valid byte
   must be mapped with the requested access. Paging still protects every page:
   an access to an unmapped page ends RUN with a #PF event. The kernel's table
   in `win16_kernel_test.c` was updated row by row (four rows now accepted,
   two new refusal rows: base page unmapped, writable data on a read-only
   base page).
4. **4 GiB DPMI limits.** DPMI 0008h with a 4 GiB limit (Windows 9x accepts it
   and the segment wraps past its base) was refused. The LDT of this process is
   bounded to its application window, so a larger page-granular request now
   ends at `CIUKI_W32_APP_LIMIT`. Win386 detects this as its
   no-wraparound case (`WrapAround = FALSE`) and then only uses blocks above
   its base, the path it already takes on NT and OS/2 hosts (`windpmi.c`,
   `__DPMIAlloc`). Departure recorded: no wrap-around below the base.
5. **Step-by-step descriptor construction.** DPMI 0.9 lets a client build a
   descriptor with 0000h (base 0, limit 0) followed by 0007h/0008h/0009h in any
   order. An intermediate state (base 0 with a 64 KiB limit) lies outside the
   window and the kernel refuses it. The host now keeps the client's
   parameters (`w16_host.deferred`), leaves the LDT entry not present until the
   descriptor becomes valid, and answers 0006h from the kept base; a load of a
   still-deferred selector is a named #NP fault. Heap-owned selectors and
   aliases keep the strict path.
6. **A freed selector left in a segment register.** After DPMI 0001h the
   next RUN entry could not pin the stale ES and the host returned status 6
   with no fault name. DPMI 0001h now zeroes DS/ES/FS/GS holding the freed
   selector ([DPMI 0001h notes](https://www.delorie.com/djgpp/doc/dpmi/api/310001.html),
   DPMI 1.0; Wine 10.0 `int31.c` does the same for Windows clients), and any
   frame selector that cannot be pinned is now the named fault
   `win16-stale-frame-selector` instead of a silent status.
7. **Unowned INT 2Fh functions faulted.** Every multiplex function other than
   1600h/160Ah/1680h ended the task (`unsupported-interrupt`). At the end of
   the INT 2Fh chain DOS returns with the registers unchanged, so an
   installation check reads "not installed"; Win386 probes WDEBUG.386 with
   AX=FA00h (`bld/watcom/h/wdebug.h`, `CheckWin386Debug`). The host now
   returns unchanged registers for unowned functions.
8. **KERNEL.207 IsDBCSLeadByte** (called 256 times by the 32-bit CRT's
   multibyte initialisation) was missing; it is a generated adapter to
   kernel32 `IsDBCSLeadByte`.

## Tests (each fails on the old code)

- `tests.host.win16.test_apps.Apps.test_win386_apps`: builds both fixtures
  with the pinned Watcom (wcc386, wlink `system win386`, wbind with
  win386.ext, wrc) and runs them on the production host. On the base code
  both end with status 126 at load (module SOUND not found), verified by
  restoring the twelve base production files and rerunning.
- `tests.host.win16.test_rt16.LoaderTests.test_undefined_dynalink_policy`:
  refusal without the policy; with it, two fixups of one missing KERNEL
  ordinal share one undefined stub patched as a far pointer; a missing name of
  a loaded DLL binds; an invalid DLL ordinal still refuses; no selector,
  block, commitment or metadata leaks.
- `tests/host/win32/win16_kernel_test.c` SET-rule rows (see item 3).

## Not delivered in this round (remaining W32-7 work)

- **Win386 DLLs** (`w386dll.ext`, `wbind -d`): the same supervisor code with
  `DLL32`; not yet built or run.
- **Universal Thunks and flat thunks.** Research: Universal Thunks are the
  Win32s `UTRegister`/`UTUnRegister` mechanism that Windows 95/98 KERNEL32
  keep for compatibility; flat thunks are the THUNK.EXE pair
  (`ThunkConnect16`/`ThunkConnect32`, `C16ThkSL01`, `QT_Thunk`, `FT_Thunk`;
  [Q154093](https://ftp.zx.net.nz/pub/archive/ftp.microsoft.com/MISC/KB/en-us/154/093.HTM)).
  Both require the 32-bit DLL and the 16-bit DLL in one address space. Under
  contract D02 the 16→32 direction can load the paired PE DLL into
  `win16host.exe`; the 32→16 direction from an ordinary Win32 process needs
  the Win16 runtime inside that process or an RPC design. That is an
  architecture decision for the lead; no connector is claimed.
- **Original-installer path** with freely redistributable Windows 3.x
  `SETUP.EXE`/LZ media, and the **remaining ownership/API schemas**
  (non-EXECUTE DDE, clipboard and drop ownership, metafiles): not started.
- The pre-existing `test_production_apps` trace-hash pins (`notepad16`,
  `write16`, `install16`) differ on the base commit already (exit codes,
  GDI subsequences and screen CRCs still match); they are not changed here.

## Round 2 (2026-11-11, from 16:07; base `57f6be604`)

### Lead decisions recorded (owner away)

1. **Descriptor SET rule.** The round-1 rule (SET needs only the page with
   the first valid byte mapped; paging protects the rest) is accepted by the
   lead: it matches DPMI uncommitted pages.
2. **Where the paired 32-bit DLL loads (contract D02).** The 32-bit DLL of a
   generic or flat thunk loads into the Win16 host process
   (`win16host.exe`), as Windows 9x loads flat-thunk 32-bit DLLs in the
   context its Win16 tasks share. Generic thunks, flat thunks (both thunk
   compiler directions, ThunkConnect16/32) and Win32s Universal Thunks where
   Windows 98 supports them are in scope. Recorded as the contract amendment
   "fx-bc-w16c round 2 amendments".
3. **Trace-hash pins.** Repin only if the drift is a correct behaviour
   change; otherwise fix the regression (result below).

### Trace-hash pins: drift explained and repinned

The notepad16/write16/install16 `trace_fnv1a` pins of
`tests/host/win16/apps/fixtures.json` were last green at `4a93716a6`
(fx-bc-w16ui) and still green at `9bba5c2eb` and at `a4fceeeac`, the first
parent of merge `179476a09` (wt/fx-bc-w32q). Each commit was exported with
`git archive` and the unchanged `test_production_apps` was run on it. The
call traces differ from the pins only in `USER.107 DefWindowProc` calls; exit
codes, GDI subsequences, GDI hashes and screen CRCs are unchanged. Two
fx-bc-w32q commits caused the drift:

- `7973e2472`: a multiline EDIT control no longer sends EN_UPDATE/EN_CHANGE
  for WM_SETTEXT. Microsoft's EN_CHANGE remarks: the notification "is not
  sent when the ES_MULTILINE style is used and the text is sent through
  WM_SETTEXT"; Wine 10.0 `edit.c` matches. notepad16's
  `SetWindowText(edit, …)` on its `ES_MULTILINE` child therefore no longer
  reaches the parent's window procedure twice (two DefWindowProc calls fewer).
- `ace54bde7`: CreateWindow now sends WM_GETMINMAXINFO and WM_NCCALCSIZE
  around WM_NCCREATE/WM_CREATE for an overlapped or sizable top-level window
  (Microsoft CreateWindow documentation; Wine 10.0 `win32u/window.c`
  `create_window` and `dlls/user32/tests/msg.c`). Each fixture's main window
  procedure passes the two new messages to DefWindowProc (two calls more in
  all three fixtures).

Both are correct Windows behaviour, so the pins are updated to the traces of
the current code: notepad16 `69a0feac`, write16 `e171e71e`, install16
`72ca1650`. hello16 is unchanged.

### Generic thunks (Windows 95, KERNEL.513-518)

Sources: Windows 95/NT 4.0 SDK `wownt16.h` (prototypes and
`CPEX_DEST_STDCALL`/`CPEX_DEST_CDECL`), Wine 10.0 `krnl386.exe16/thunk.c`
(`LoadLibraryEx32W16`, `GetProcAddress32W16`, `FreeLibrary32W16`,
`GetVDMPointer32W16`, `CallProc32W16`, `CallProcEx32W16`) and
`krnl386.exe16.spec` (ordinals). Decisions:

- `LoadLibraryEx32W`, `FreeLibrary32W` and `GetProcAddress32W` (name, or
  ordinal when the high word is 0) call the host's `LoadLibraryExA`,
  `FreeLibrary` and `GetProcAddress` in `win16host.exe`. A NULL name returns 0.
- `CallProc32W(p1..pn, lpProc32, fAddressConvert, cParams)` is Pascal: the
  host pops 12+4n bytes; mask bit k converts the k-th parameter counted from
  the last (bit 0 = pn); the target is stdcall.
  `_CallProcEx32W(cParams, fAddressConvert, lpProc32, p1..pn)` is cdecl
  (the caller pops); bit k converts p(k+1); bit 31 of cParams selects a
  cdecl target. At most 32 parameters; a larger count is the named fault
  `win16-thunk-arguments`.
- Pointer conversion is the selector base plus offset: guest selectors map
  this process's own linear addresses, so the result is the flat pointer
  Windows' MapSL returns. A NULL or invalid 16:16 pointer converts to NULL,
  as GetVDMPointer32W reports an invalid address. GetVDMPointer32W real mode
  (fMode 0) maps the segments this host maps for DPMI 0002h (0000h, 0040h,
  F000h); others give NULL.
- The native call (`main.c` `call32`) pushes the arguments right to left and
  restores ESP from a callee-saved register, so stdcall and cdecl targets
  both return to a balanced stack. While the 32-bit code blocks, the host
  releases its task token through the existing USER wait hooks, as Windows
  releases the Win16Mutex around the call (Wine `ReleaseThunkLock`).

### Flat thunks, 16->32 (SL)

Sources: Wine 10.0 `krnl386.exe16/thunk.c` (`ThunkConnect16`,
`ThunkConnect32`, `C16ThkSL`, `C16ThkSL01`, `_loadthunk`, data layouts
`ThunkDataSL16`/`ThunkDataSL32`), `tools/winebuild/relay.c`
(`CallFrom16Thunk`: "EBX … such that EBX+22 points to the first argument …
EBP … point[s] to the return address … The called function returns with CX
set to the number of bytes to be popped"), `ne_segment.c`
(`NE_CallDllEntryPoint`), [Q154093](https://ftp.zx.net.nz/pub/archive/ftp.microsoft.com/MISC/KB/en-us/154/093.HTM)
and Pietrek, [DDJ 1996 "Thunking in Windows 95"](https://jacobfilipp.com/DrDobbs/articles/DDJ/1996/9614/9614c/9614c.htm)
(QT_Thunk only). Decisions:

- **DllEntryPoint.** KERNEL now calls the exported `DllEntryPoint` of a 16-bit
  DLL whose expected Windows version is 4.0 or later, after LibMain with
  DLL_PROCESS_ATTACH and before WEP with DLL_PROCESS_DETACH, with Wine's
  argument frame (dwReason, hInst, wDS, wHeapSize, 0, 0). The result is
  ignored, as in Wine and Windows 9x.
- **ThunkConnect16 (KERNEL.651).** For `SL01` data it records the connection
  (16-bit data, module names), writes `fpData` (here the linear address of
  the 16-bit record; no separate ThunkDataSL is needed because the host
  handles every call) and loads the 32-bit DLL at once when `flags2` bit 31
  asks for preloading. `LS01` returns 1 (Wine: nothing to do). Detach frees
  the 32-bit DLL the connection loaded.
- **ThunkConnect32 (KERNEL32).** New `sdk/win32/kernel32/thunk.c`. It checks
  the magic and forwards to the provider that `win16host.exe` registers at
  start (`CiukiSetWin16ThunkProvider`); a process without a Win16 runtime
  fails the connection (ERROR_CALL_NOT_IMPLEMENTED), so the DLL's DllMain
  fails as on a system without the 16-bit side. The host finds the 16-bit
  module and its exported thunk data by name, checks magic and checksum
  (Wine `_loadthunk`), requires ThunkConnect16 to have run (`fpData`),
  writes `ThunkDataSL32.data` and registers the target table at the thunk
  data name plus `offsetTargetTable`, exactly as Wine computes it.
- **C16ThkSL01/C16ThkSL (KERNEL.631/630).** The thunk entry jumps here with
  CX = target × 4, EAX = its stub and EDX = the 16-bit thunk data (631), or
  EDX = a flat target table (630). The first call loads the 32-bit DLL when
  no ThunkConnect32 has registered targets; with no connection the call
  returns `apiDatabase[n].errorReturnValue` and pops its `nrArgBytes` plus
  the return address (Wine's error path). This host never patches the stub
  (Windows does): every call takes the same checked path, which gives the
  same result. The 32-bit body runs natively (`main.c` `w16_call_sl`, i686
  assembly) with EBX = the flat 16-bit frame (EBX+18 the caller's return
  address, EBX+16 the caller's BP, EBX+22 the first argument) and EBP = the
  return-address slot on the 32-bit stack; EAX/EDX return to the caller and
  CL bytes are popped (CH cleared as Wine does).
- **K32Thk1632Prolog/Epilog** are exported and preserve every register: on
  Windows 95 they release and reacquire the Win16Mutex around the 32-bit
  body; this host releases its token in its wait hooks instead.

### KEYBOARD fixture

`kbd16.c` calls all eleven KEYBOARD API ordinals by GetProcAddress:
AnsiToOem/OemToAnsi (é ↔ 82h, result -1 as the Windows 3.1 SDK returns),
the Buff forms with a length that stops early, VkKeyScan, MapVirtualKey,
OemKeyScan (scan code 1Eh for A), GetKeyboardType (4), GetKBCodePage,
ToAscii and GetKeyNameText.

### Tests (round 2)

- `test_apps.Apps.test_generic_thunks` (new; exit 255 = every check): fails
  on the base runtime (exit 1: KERNEL has no generic thunk entries).
- `test_apps.Apps.test_flat_thunks` (new; exit 15 connected, exit 1 with no
  ThunkConnect32): fails on the base runtime (`win16-undefined-dynalink`
  for C16ThkSL01; DllEntryPoint was never called).
- `test_apps.Apps.test_keyboard_driver_api` (new; exit 77): coverage of the
  round-1 KEYBOARD module, which fails before round 1 (no KEYBOARD module).
- `test_kernel32.Kernel32Files.test_fx_bc_w16c_thunk_connect32` (new).
- `test_apps.Apps.test_production_apps`: green again with the repinned traces.

### Not done in round 2 (handover)

- **32->16 flat thunks (LS01).** Needs the KERNEL32 register entry points
  `QT_Thunk`, `FT_Prolog`, `FT_Thunk`, `FT_Exit0..56`, `SMapLS*`/`SUnMapLS*`,
  `MapLS`/`MapSL`/`UnMapLS`, `MapSLFix`/`UnMapSLFixArray` and
  `Common32ThkLS`/`OT_32ThkLSF` (Wine `thunk.c` shows each contract), with a
  provider call that runs the 16-bit target as a nested RUN of the calling
  task (the host's callback path). `ThunkConnect32` with `LS01` returns 0
  until then.
- **Universal Thunks** (`UTRegister`/`UTUnRegister`, Wine `utthunk.c`). On
  Windows 98 a Win32 process registers a 16-bit DLL; under the D02
  amendment this works only inside the Win16 host process. An ordinary
  Win32 process would need the Win16 runtime in its own address space or an
  RPC design: a decision for the lead.
- Win386 DLLs (`w386dll.ext`), the original Windows 3.x SETUP.EXE path with
  redistributable LZ media, and the remaining DDE/clipboard/drop/metafile
  ownership schemas: not started in this round.

## Round 3 (2026-11-11, from 16:30; base `12f1e1f29`)

### Lead decision recorded

**Universal Thunks** (`UTRegister`/`UTUnRegister`) behave as on Windows NT
for ordinary Win32 processes: CiukiOS Win32 processes do not share the Win16
address space, so `UTRegister` returns FALSE with ERROR_CALL_NOT_IMPLEMENTED
(120, the error Microsoft documents for functions a platform does not
implement) and `UTUnRegister` does nothing. Inside `win16host.exe` they would
work only if the flat-thunk machinery made that cheap; it does not: Wine's
`utthunk.c` needs a native code stub per registration (`UTGlue32`) and a
16-bit callable entry that reaches the 32-bit callback (`UTGlue16`), neither
of which the QT/FT path provides. They are therefore refused there too, to be
revisited only if a real program needs them. Contract amendment "fx-bc-w16c
round 3 amendments".

### 32->16 flat thunks (LS)

Sources: Wine 10.0 `dlls/krnl386.exe16/thunk.c` (`ThunkConnect32` LS01
branch, `_write_qtthunk`, `_write_ftprolog`, `__regs_QT_Thunk`,
`__regs_FT_Prolog`, `__regs_FT_Thunk`, `FT_Exit0..56`, data layouts
`ThunkDataLS16`/`ThunkDataLS32`), Wine 10.0 `dlls/krnl386.exe16/selector.c`
(`MapLS`, `UnMapLS`, `MapSL`, `MapSLFix`, `UnMapSLFixArray`, `SMapLS`,
`SUnMapLS`, `SMapLS_IP_EBP_n`, `SUnMapLS_IP_EBP_n`), Wine 10.0
`dlls/kernel32/kernel32.spec` (the export set), Pietrek,
[DDJ 1996 "Thunking in Windows 95"](https://jacobfilipp.com/DrDobbs/articles/DDJ/1996/9614/9614c/9614c.htm)
and [Q154093](https://ftp.zx.net.nz/pub/archive/ftp.microsoft.com/MISC/KB/en-us/154/093.HTM).
Decisions:

- **ThunkConnect32 LS01.** The host checks the 16-bit thunk data (magic,
  checksum, Wine `_loadthunk`), loads the 16-bit DLL for the calling task
  when it is not loaded (Wine `LoadLibrary16`), and stores
  `ThunkDataLS32.targetTable` (08h) = MapSL of `ThunkDataLS16.targetTable`.
  KERNEL32 then writes the relay stubs at `offsetQTThunk` (1Ch) and
  `offsetFTProlog` (20h) byte for byte as Wine (`xor ecx,ecx; mov cl,[ebp-4];
  mov edx,[4*ecx+table]; mov eax,QT_Thunk; jmp eax` and `movzx edx,cl;
  mov edx,[4*edx+table]; push FT_Prolog; ret`). Detach writes nothing.
- **QT_Thunk** (EDX = 16:16 target): the argument block is the EBP-ESP range
  at most 64 bytes (Wine copies the whole range because programs do not
  always reserve the 64-byte scratch area). **FT_Thunk**: target at EBP-52,
  conversion map at EBP-20, block EBP-ESP-64 bytes (at most 128). Both
  return EAX, ECX, EDX from the 16-bit target, keep EBX, ESI, EDI, EBP, and
  remove from the 32-bit stack the bytes the target popped (RETF n).
  **FT_Prolog** builds Wine's frame (saved EBX/ESI/EDI/ECX at EBP-4..-16, map
  0 at EBP-20, EAX at EBP-48, EDX at EBP-52, ESP = EBP-64); **FT_ExitN**
  moves EBX to EAX, restores EBX/ESI/EDI, `leave`, `ret N`.
- **The 16-bit call** (`w16_host_call16`) runs on the task whose thread holds
  the Win16 lock (the thread a 16->32 thunk body runs on); a thread without
  it (or a process without the runtime) is refused without a call, as the
  32-bit side cannot enter Win16 there. The block is copied to the task's
  16-bit stack, a far return to the host stub is pushed, EAX..EDI are
  loaded; DS/ES/FS/GS and BP keep the task's values (the flat 32-bit
  selectors are not Win16 selectors; exported 16-bit functions load their own
  DS). The boundary allows the target to leave its arguments on the stack
  (cdecl), so the balance check accepts `sp` in `[base-bytes, base]` for
  this call only.
- **FT pointer conversion.** Bit n of the map selects the DWORD at word
  offset 2n of the block (Wine's description "the DWORD starting at
  ESP+4 + 2*i" and the word-packed 16-bit frame; Wine's code indexes
  DWORDs, which cannot address a far pointer after a WORD argument). The
  pointer must point into the block (a structure the thunk code copied
  there) and becomes SS:offset of its copy; NULL stays NULL; anything else is
  the named fault `win16-thunk-pointer`. After the call the block is copied
  back from the 16-bit stack with the converted slots restored, so the thunk
  code reads what the target wrote into the structures. Wine copies back its
  own pre-call copy (contrary to its comment "Copy modified buffers back");
  CiukiOS follows the comment.
- **MapLS/UnMapLS/MapSL.** As Wine: a pointer below 64 KiB maps to itself;
  otherwise one 64 KiB writable data selector per base, reference counted and
  kept for reuse. Wine aligns the base to 32 KiB; CiukiOS bases it on the
  pointer's page because the descriptor SET rule needs the base page mapped
  (round 1), and clips the limit to the selector window, so at least 60 KiB
  past the pointer stay reachable. MapLS needs the Win16 lock. MapSL is the
  selector base plus offset (NULL for an invalid selector); MapSLFix is MapSL
  (selectors of this host never move while referenced); UnMapSLFixArray
  keeps EAX and pops 8 bytes. The SMapLS forms are Wine's assembly.
- **Provider record.** Round 2's single connect pointer becomes
  `struct ciuki_win16_thunk_provider` (`sdk/win32/include/w32/win16_thunk.h`:
  size, connect, call16, map_ls, unmap_ls, map_sl), registered by
  `win16host.exe`; ABI rows in `tests/host/win32/kernel32_thunk_test.c`.

### Win386 DLLs (w386dll.ext)

Source: Open Watcom 1.9 `samples/dll` (dll32.c, gen16.c, dll16.c, makefile)
from the pinned installer, supervisor source `bld/win386/asm/windll.asm`
(LibEntry, WEP, `DLL&num` entries) and `bld/win386/c/libmain.c`, and the
32-bit runtime `bld/clib/startup/a/cstrtw32.asm` (`__WEP`), all from the
pinned `open_watcom_1.9.0-src.tar.bz2`. The sample runs unchanged except one
line: OW 1.9's `_win386.h` prototypes `WEP` while `#define int short` and an
empty `__far` are active (a near short function), so the sample's
`int FAR PASCAL WEP( int )` no longer compiles; the runtime's `__WEP` calls
WEP as a far function (`push eax; push cs; call WEP`), so the builder renames
the header prototype and defines `short FAR PASCAL WEP( short )`.

Defects found by running it:

1. **The supervisor reads its own module file.** `LibMain` →
   `Init32BitTask` opens the path GetModuleFileName returns and reads the
   bound REX image. The host fixture's DLL search returned the bytes only;
   the module file is now also on the fixture disk at that path (a harness
   defect, not a host one: the image's Win16 DLLs are files).
2. **A freed selector in a suspended frame (class).** The supervisor's WEP
   (called by FreeLibrary) frees its flat selectors with DPMI 0001h while
   the caller's GS, saved across the nested WEP call, still names one; at
   the next RUN entry the host refused it (`win16-stale-frame-selector`).
   On the CPU the register keeps its cached descriptor until it is
   reloaded; this host reloads every register at each RUN entry, so a data
   segment register (DS/ES/FS/GS) naming a freed LDT selector now becomes
   null there, extending the round-1 DPMI 0001h rule to every suspended
   frame (callbacks, DLL entry/WEP, thunks). CS and SS keep the named fault.

### Tests (round 3)

- `tests.host.win32.test_kernel32.Kernel32Files.test_fx_bc_w16c_i386_flat_thunk_entries`
  (new): the kernel32 thunk test built with `clang -m32` (Linux i386,
  ASan/UBSan, leak detection on) runs QT_Thunk, FT_Prolog + FT_Thunk +
  FT_Exit12, SMapLS/SUnMapLS, the `_IP_EBP_n` forms and UnMapSLFixArray as
  real i386 code against a provider model, and checks the LS01 relay stubs
  point at QT_Thunk/FT_Prolog. Cannot build on the old code (no
  `win16_thunk.h`, no entry points).
- `test_kernel32.Kernel32Files.test_fx_bc_w16c_thunk_connect32` (extended):
  LS01 stubs, MapLS/MapSL without and with a runtime, UTRegister refusal,
  provider ABI rows.
- `tests.host.win16.test_apps.Apps.test_flat_thunks` (extended, exit 31):
  `thkdll16.asm` gains `THK_THUNKDATA16LS` (LS01) and five 16-bit targets;
  the 32-bit body of the new SL target `ThkLs` connects LS01 and calls them
  back through `w16_host_call16`: Pascal DWORD result and pop count, a MapLS
  alias written by `rep stosb` with reference counting, an FT structure
  pointer with copy-back, a cdecl target (popped 0), registers in and out,
  and the refusals (oversized block, unloadable 16-bit DLL). Fails on the
  old code (no `w16_host_call16`; LS01 refused).
- `tests.host.win16.test_apps.Apps.test_win386_dll` (new): Open Watcom's
  DLL sample on the production host, every MessageBox result checked
  (RC1 77777777, RC2 12345679, RC3 be021fdb, WEP 1). On the old host code it
  fails with `win16-stale-frame-selector` after FreeLibrary (checked by
  disabling the new frame rule).

### Not done in round 3 (handover)

Stopped at a clean item boundary (items 1 and 2 complete) to keep context for
the verification; items 3 and 4 are not started in code. Findings for the
next round:

- **Original Windows 3.x installer path.** The Microsoft Setup Toolkit form
  is a small `SETUP.EXE` bootstrapper that reads `SETUP.LST` (`[Params]`
  WndTitle/TmpDirName/CmdLine, `[Files]` `src_ = dst` pairs), creates a
  temporary directory on the temp drive, expands the listed files with LZ
  (including `VER.DL_` for the setup engine's own use), runs the engine with
  WinExec and waits for it (GetModuleUsage polling with Yield), then deletes
  the files and the directory. What is missing on this host:
  1. KERNEL.92 `GetTempDrive` (Wine 10.0 `krnl386.exe16/file.c`: AL = drive
     letter of GetTempPath, AH = ':', DX = 1) and KERNEL.97
     `GetTempFileName` (drive 0 = current drive, TF_FORCEDRIVE 80h, prefix
     gets a leading '~', then GetTempFileNameA) are not exported.
  2. The host fixture harness has no second task: `ops.worker` is NULL and
     `wait`/`wake` are no-ops, so a WinExec'd child never runs and a
     bootstrapper's wait loop cannot be tested. A harness worker (one thread
     per task with its own USER-model thread id, futex-style wait/wake on the
     host token) is needed first.
  3. The harness DOS backend implements only 3Ch/3Dh/3Eh/3Fh/40h/42h; a
     bootstrapper needs 39h/3Ah/41h (and 36h free space).
  4. **VER.DLL and the other redistributable system modules.** Windows 98
     has `SYSTEM\VER.DLL` (and COMMDLG, LZEXPAND, TOOLHELP, DDEML, SHELL)
     as files with 4.x versions, so VerFindFile/VerInstallFile of a 3.1
     copy answer VIF_SRCOLD; CiukiOS provides these modules as builtins with
     no file, so a setup sees "not installed" and copies the old file into
     SYSTEM. Loading is unaffected (builtins win by module name), but
     GetFileVersionInfo on the file then reports 3.1. The fix needs the
     Windows 98 file versions of each builtin module from a primary source
     (not invented) and a decision on whether the image carries
     version-resource stubs or VER answers for builtins.
  Freely redistributable original media were not found locally; the
  candidates (Win32s 1.30c, Video for Windows 1.1e runtime, both MS Setup
  Toolkit installers) need a pinned download and hash before use.
- **DDE, clipboard, drop and metafile ownership schemas.** `sdk/win16/ui/dde.c`
  converts only INITIATE/ACK/TERMINATE/EXECUTE (named refusal
  `win16-dde-data-protocol-unimplemented` for DATA, POKE, ADVISE, REQUEST,
  UNADVISE); 16-bit clipboard handle transfer, HDROP and GDI metafiles have
  no adapters yet (fx-bc-w16ui "Still unclosed").

## Round 4 (2026-11-11; base `d132109d2`)

### Lead decision recorded

**VER answers for builtin 16-bit system modules.** VER reports the
Windows 98 Second Edition file version for the 16-bit system modules this
host provides as builtins and Windows 98 installs as files in SYSTEM; no
version stub file is placed on the image. A Windows 3.1 setup then sees the
installed module as newer and keeps it, as on Windows 98.

- Version source: Microsoft KB 206071, "General information about Windows 98
  and Windows 98 Second Edition hotfixes"
  (<https://ftp.zx.net.nz/pub/archive/ftp.microsoft.com/MISC/KB/en-us/206/071.HTM>):
  Windows 98 is 4.10.1998, Windows 98 Second Edition 4.10.2222, and "the
  files that are included with the indicated release ... have the indicated
  version stamp". No Microsoft per-file list for the 16-bit DLLs was found
  (the Resource Kit's Appendix B,
  <https://learn.microsoft.com/en-us/previous-versions/cc768163(v=technet.10)>,
  lists no versions), so every module carries 4.10.2222
  (FILEVERSION 4.10.0.2222, dwFileVersionMS 0004000Ah, LS 000008AEh).
- Modules answered: KRNL386.EXE, USER.EXE, GDI.EXE, SHELL.DLL, COMMDLG.DLL,
  MMSYSTEM.DLL, VER.DLL, TOOLHELP.DLL, LZEXPAND.DLL (VFT_DLL), SOUND.DRV
  (VFT_DRV, VFT2_DRV_SOUND) and KEYBOARD.DRV (VFT_DRV, VFT2_DRV_KEYBOARD),
  the builtins of `sdk/win16/host/tasks.c`. DDEML is not answered: the host
  has no DDEML builtin, so a setup must still install DDEML.DLL (answering
  it would leave the program without the module). WINMEM32 is a builtin but
  not a Windows 98 SYSTEM file and is not answered.
- Behaviour (`sdk/win16/ui/version.c`), only while SYSTEM has no file of that
  name: GetFileVersionInfoSize/GetFileVersionInfo return a 72-byte 16-bit
  VS_VERSION_INFO; VerFindFile reports SYSTEM as szCurDir and sets
  VFF_CURNEDEST when the destination differs; VerInstallFile into SYSTEM
  follows Wine 10.0 `dlls/version/version.c` VerInstallFileA: the source is
  expanded (LZ) to a `VERxxxx.TMP` in the destination, its version is read
  (NE version resource, else the PE VS_FIXEDFILEINFO), an older source
  returns VIF_TEMPFILE | VIF_MISMATCH | VIF_SRCOLD with the temporary name,
  a newer one is renamed into place. With VIFF_FORCEINSTALL the native
  VerInstallFileA installs the file as Windows 98 would.

### Windows 3.x installer path

- **KERNEL.92 GetTempDrive, KERNEL.97 GetTempFileName** (`sdk/win16/ui/kernel.c`):
  Wine 10.0 `dlls/krnl386.exe16/file.c` and `krnl386.exe16.spec`: AL =
  upper-case drive letter of GetTempPath, AH = ':', DX = 1; drive 0 is the
  current drive, TF_FORCEDRIVE (80h) with a valid drive uses its root, else
  the temporary path; unique 0 creates the file. Windows 3.1 behaviour from
  Microsoft's "Tip 70: Creating Temporary Files"
  (<https://techshelps.github.io/MSDN/TECHART/html/msdn_msdn70.htm>): TEMP
  drive or first hard disk, TF_FORCEDRIVE, a 144-character buffer. Name:
  `~` plus the first three prefix characters and four hex digits, the 8.3
  form Windows 3.x programs left (`~WRF0003.TMP`); Wine truncates the prefix
  to two characters because it reuses the Win32 three-character rule after
  its `~` (recorded departure from Wine).
- **Harness DOS backend** (`tests/host/win16/app16_host_test.c`,
  `app16_files.c`): INT 21h 39h, 3Ah, 41h on the fixture disk with MS-DOS
  error codes (2 file, 3 path, 5 access) and 36h free space (512-byte
  sectors, 64 per cluster, 60000 clusters, 40000 free; FFFFh for an invalid
  drive).
- **Second task in the fixture harness.** The USER model of
  `tests/host/win32/user32/kernel_bridge.c` has two threads in the host
  process; the first task runs on thread 0, a WinExec'd child on thread 1
  (`ops.worker`). The harness is one native thread: the child runs to its
  exit when the parent gives up the Win16 lock in `w16_host_yield` (the
  `pause` op), which is the order a SETUP.EXE bootstrapper that polls
  GetModuleUsage with Yield observes. A child that waits for its parent is
  not modelled; the production host has real worker threads (`main.c`).
  A module named with a directory is loaded from the fixture disk (an engine
  expanded into the temporary directory).
- **Freely redistributable LZ-compressed SETUP fixture.** No Microsoft media
  is pinned locally; the fixture is authored for CiukiOS in the Microsoft
  Setup Toolkit form (MIT): `tests/host/win16/apps/setup16.c` (bootstrapper:
  SETUP.LST `[Params]` TmpDirName/CmdLine and `[Files]`, temporary
  directory on the GetTempDrive drive, LZOpenFile/LZCopy, WinExec, wait on
  GetModuleUsage with Yield, then remove files and directory) and
  `setupeng.c` (engine: GetTempFileName, VerFindFile/VerInstallFile for a
  private EXE, the Windows 3.1-style COMMDLG.DLL 3.10.0.103 and a new shared
  DLL, VER query of SYSTEM\COMMDLG.DLL, WritePrivateProfileString, a log).
  The media files are SZDD-compressed by `app_fixtures.szdd`, a real LZSS
  coder of the COMPRESS.EXE format (ring of 4096 bytes starting at 4096-16
  filled with spaces, flag bytes LSB first, 3..18-byte matches) checked by
  an independent expander before use and read by the production LZEXPAND
  (`sdk/win32/lz32`, libmspack szddd.c).

### DDE, clipboard, drop and metafile ownership

Sources: Wine 10.0 `dlls/user.exe16/message.c` (WINPROC_CallProc16To32A and
32To16 DDE cases, convert_handle_16_to_32/32_to_16), `dlls/user.exe16/user.c`
(SetClipboardData16, GetClipboardData16), `dlls/shell.dll16/shell.c`
(DROPFILESTRUCT16, DragQueryFile16, DragQueryPoint16, DragFinish16),
`dlls/gdi.exe16/metafile.c` (create_metafile16/32, PlayMetaFile16,
EnumMetaFile16, PlayMetaFileRecord16, GetMetaFileBits16, SetMetaFileBits16,
IsValidMetaFile16) and the 16-bit spec files for the ordinals; Microsoft
WM_DDE_DATA, WM_DDE_POKE, WM_DDE_ADVISE, WM_DDE_EXECUTE and WM_DDE_ACK
remarks (who frees hData/hOptions/hCommands), SetClipboardData remarks (the
system owns the data), PackDDElParam (a posted ACK, DATA, POKE, ADVISE is
packed; the INITIATE answer is not).

Decisions (contract amendment "fx-bc-w16c round 4 amendments"):
- `sdk/win16/ui/dde.c` replaces the EXECUTE-only ledger with one transfer
  ledger for ADVISE, DATA, POKE, EXECUTE and WM_DROPFILES. Wine leaks the
  copies ("FIXME don't know how to free allocated memory"); here the bridge
  frees exactly the block that the Microsoft rules give to nobody (rules in
  the file header and the amendment).
- Native handles are flat addresses above 64 KiB; atoms and 16-bit handles
  are words. A word ACK value is an atom when GlobalGetAtomName knows it,
  else a 16-bit handle when the guest heap knows it (Wine prefers the handle
  when both; this host prefers the atom, because a valid atom value can also
  be a live selector in a large LDT).
- Clipboard (`sdk/win16/ui/transfer.c`): USER.137-149, 193, 248, 402;
  CF_ENHMETAFILE refused by name (Wine: FIXME, no Win16 form).
- SHELL.11-13 work on the guest block; DragQueryPoint returns nonzero for a
  client-area drop (Windows 3.1 SDK semantics; Wine returns
  fInNonClientArea).
- GDI.123-127, 151, 159, 160, 175, 176, 196, 410: a 16-bit metafile is a
  global block; GetMetaFile reads the file itself (gdi32 has no GetMetaFileA).
- USER.270 GlobalFindAtom, 271 GlobalGetAtomName and 430 lstrcmp were
  missing (the transfer fixture's imports).

### Defects found and fixed (whole classes)

1. **Export ordinals.** GDI.61 named `CreatePenIndirect` and ran the LOGPEN
   adapter: GDI.61 is CreatePen, 62 CreatePenIndirect (Wine 10.0
   gdi.exe16.spec). A program calling CreatePen read its style/width as a
   far pointer (`win16-buffer-read`). Fixed, and the class is closed by
   `test_ui.UiTests.test_export_ordinals_match_wine`, which compares every
   exports.json (module, ordinal) with the Wine spec name (no other
   mismatch: USER.420 is Wine's `_wsprintf`).
2. **Deferred selector release in suspended frames.** GlobalFree of a block
   whose selector is pinned by the caller's frame (a window procedure that
   frees the hData it locked, ES still naming it) defers the release and
   hides the descriptor (`sel16.c`); the round 3 RUN-entry rule nulled only
   W16_SEL_FREE entries, so the next RUN was refused
   (`win16-run-refused`, ES not present). Entries flagged
   W16_SELF_DEFERRED_FREE are freed selectors for that rule now.
3. **Sign-extended lParam in the 64-bit model.** A REQUEST/UNADVISE/
   INITIATE lParam above 7FFFFFFFh came back sign-extended from the user32
   model and the old range check returned failure without a reason; the
   words are taken as 32 bits.

### Tests (round 4)

- `tests.host.win16.test_apps.Apps.test_setup_toolkit_installer` (new):
  bootstrap exit 42, engine (second task) exit 0, files on the fixture disk
  checked (expanded APP.EXE, CIUKIDLL.DLL in SYSTEM, no COMMDLG.DLL and no
  `.TMP` in SYSTEM, temporary directory removed, INI and log). On the old
  code the imports KERNEL.92/97 fail to bind; with the VER decision disabled
  (checked) the engine exits 107 (COMMDLG.DLL not found in SYSTEM).
- `tests.host.win16.test_apps.Apps.test_data_transfers` (new, `xfer16.c`,
  exit 55): DDE REQUEST/DATA, POKE with fRelease, ADVISE plus hot-link DATA,
  UNADVISE, TERMINATE; clipboard CF_TEXT (identity), registered format,
  CF_METAFILEPICT played, CF_BITMAP, enumeration and priority; metafile
  record/trade/copy/play, EnumMetaFile with PlayMetaFileRecord and a pen in
  the handle table; WM_DROPFILES with DragQueryFile/DragQueryPoint/
  DragFinish. On the old code it fails (no USER/GDI/SHELL exports; then the
  deferred-selector and GDI.61 defects, each checked).
- `tests.host.win16.test_ui.UiTests.test_transfers` (new,
  `ui_transfer_test.c`, leak detection on): fourteen DDE ownership
  scenarios against native and guest heap models with every block counted
  (positive/negative ACK, fRelease without fAckReq, failed post, native
  DATA/ADVISE/EXECUTE to 16-bit, 16-bit EXECUTE to native, same-host round
  trip, POKE without fRelease, TERMINATE cleanup, GlobalFree hook, REQUEST/
  UNADVISE/INITIATE-ACK words, shutdown), DROPFILES <-> DROPFILESTRUCT16
  byte layouts (ANSI and wide), SHELL drag-drop, clipboard formats with
  METAFILEPICT/METAFILEPICT16 layouts, metafile adapters. Cannot build on
  the old code.
- `tests.host.win16.test_ui.UiTests.test_export_ordinals_match_wine` (new):
  fails on the old exports.json (GDI.61).

### Remaining and not host-provable

- Original Microsoft Setup Toolkit media (Win32s 1.30c, Video for Windows
  1.1e runtime) are not pinned; the authored fixture reproduces their flow.
- The harness's second task runs to completion inside the parent's yield;
  real two-thread interleaving (the child waiting on the parent, DDE between
  two tasks of one group) is production-only (`main.c` workers) and needs
  the lead's QEMU run.
- 16-bit DDEML (the DDEML.DLL API) is not a builtin; programs that import it
  load DDEML.DLL from their media (the VER decision leaves it installable).

## fx-w16r7

Research and implementation decisions for review findings 1–26:

- Findings 5–6: retain the Windows 3.1 144-byte filename buffer and the
  Wine [GetTempFileName16 sequence](https://raw.githubusercontent.com/wine-mirror/wine/master/dlls/krnl386.exe16/file.c),
  but check the complete name before writing its suffix or creating a file.
  The Microsoft [WMF META_HEADER definition](https://learn.microsoft.com/en-us/openspecs/windows_protocols/ms-wmf/d169108a-e3fe-436a-bb44-bea61a46ce56)
  and [WMF specification](https://learn.microsoft.com/en-us/openspecs/windows_protocols/ms-wmf/)
  define sizes in WORDs. Check header and remaining record extents before
  multiplying a record size or invoking an enumeration callback.
- Findings 1–4: the contract's target provenance and exclusive runtime-state
  ownership apply to both generic and flat thunks. Wine's
  [thunk.c](https://raw.githubusercontent.com/wine-mirror/wine/master/dlls/krnl386.exe16/thunk.c)
  (`WOW_CallProc32W16`, `ReleaseThunkLock`/`RestoreThunkLock`, `_loadthunk`)
  releases the lock across native bodies and acquires an NE library reference.
  Native [GetProcAddress](https://learn.microsoft.com/en-us/windows/win32/api/libloaderapi/nf-libloaderapi-getprocaddress)
  validates HMODULE values, including handles supplied by 32-bit code;
  provenance tracking does not restrict modules to LoadLibraryEx32W results.
- Findings 7–9: Microsoft [WM_DDE_DATA](https://learn.microsoft.com/en-us/windows/win32/dataxchg/wm-dde-data)
  assigns ownership per message, and [clipboard operations](https://learn.microsoft.com/en-us/windows/win32/dataxchg/clipboard-operations)
  transfer memory ownership to the system. Independent messages require
  independent copies; clipboard guest storage must survive task cleanup.
- Findings 11–13: preserve the original's ACK obligation after a receiver
  frees its guest copy; notify the ledger only after GlobalFree succeeds.
  [WM_DDE_ADVISE](https://learn.microsoft.com/en-us/windows/win32/dataxchg/wm-dde-advise)
  permits a receiving server to free options before acknowledging. Queue
  rejection, packing failure and failed WM_DROPFILES posts all roll back
  allocations; successful drops to native receivers hand ownership over.
- Finding 10: Microsoft [Windows 3 Developer's Workshop, chapter 6](https://www.bitsavers.org/pdf/microsoft/windows_3.0/Microsoft_Windows_3_Developers_Workshop_1991.pdf)
  specifies shared GDI handles in DDEDATA/DDEPOKE Value; the standard-format
  reference assigns the nested metafile's deletion to the picture owner.
  DATA/POKE now widen/narrow bitmap and palette handles through the GDI map
  and deep-convert METAFILEPICT16, metafile bits and the picture handle.
  New nested resources follow each message's ACK, failure and ownership
  rules, including free-before-ACK. CF_ENHMETAFILE retains the existing
  Win16 named-refusal policy used by the clipboard adapter. Wine 10.0
  `user.exe16/user.c` and `gdi.exe16/metafile.c` supply the picture layouts;
  `user32/dde_misc.c` serializes bitmap contents for its own DDEML layer,
  which is distinct from the message-based shared-handle API here.
- Findings 14–15: use the native host's existing
  [clipboard sequence](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-getclipboardsequencenumber)
  to invalidate cached guest blocks across external generations, including
  native handle reuse. This is an internal host mechanism, not an added
  Win16 export or a claim that Windows 98 documents that Win32 API.
  [Standard format semantics](https://learn.microsoft.com/en-us/windows/win32/dataxchg/standard-clipboard-formats)
  select GDI mapping for CF_DSPBITMAP and global-memory copying for 0300h–03FFh.
- Findings 16–18: preserve raw parameters for every standalone DPMI setter,
  apply the existing no-wrap clamp whenever construction completes, clear
  deferred state after a successful full descriptor replacement, and
  validate the selector before consulting deferred state. Sources:
  [DPMI 0007h](https://www.delorie.com/djgpp/doc/dpmi/api/310007.html),
  [DPMI 000Ch](https://www.delorie.com/djgpp/doc/dpmi/api/31000c.html), and the
  existing Win386 clamp amendment. Real-mode pointer translation uses the
  same descriptor extent check as protected-mode translation.
- Findings 19–22: compare type and subtype as well as version; use a
  validated NE version resource or the native VERSION PE resource lookup,
  never a byte-signature scan; honor the current directory and
  VIFF_DONTDELETEOLD; preserve rename and sharing/access error flags.
  Sources: [VerInstallFileA](https://learn.microsoft.com/en-us/windows/win32/api/winver/nf-winver-verinstallfilea)
  and Wine 10.0 [VERSION implementation](https://raw.githubusercontent.com/wine-mirror/wine/wine-10.0/dlls/version/version.c).
- Findings 23–25: Unicode drop lists use the existing CP1252 mapping,
  centralized with version-resource conversion (Microsoft's
  [CP1252 table](https://www.unicode.org/Public/MAPPINGS/VENDORS/MICSFT/WINDOWS/CP1252.TXT));
  DragQueryFile's capacity is unsigned (Wine 10.0
  `dlls/shell.dll16/shell.c`, `DragQueryFile16`, UINT16 `wFileLength`);
  [ToAscii](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-toascii)
  writes its complete output WORD, including dead-key results.
- Finding 26 is covered with LS retention: quote the complete partner
  filename at the existing command-parser boundary. The acquired use is
  assigned to the PE connection, released on detach or host teardown, and
  unwound if validation fails. Wine `_loadthunk` uses LoadLibrary16.

The changed private host/UI records do not alter the kernel ABI or public
SDK headers. No new panic path or vendored code is added.

Regression coverage is in `host_execution_test.c` (provenance, native token
release/reentry, LS retention and rollback, full partner filenames, all six
descriptor setter orders, replacement and BIOS bounds, ToAscii),
`ui_services_test.c` (temporary-name boundaries), `ui_transfer_test.c`
(independent DDE copies in both directions, same-process native receivers,
ACK/free/rollback/drop lifetimes, nested graphics, clipboard generations and
formats, malformed metafiles, Unicode drops and unsigned capacity),
`ui_runtime_binding_test.c` (failed GlobalFree and system ownership of every
huge-block selector tile), and `ui_version_install_test.c` (type/subtype,
resource provenance, current-directory cleanup and rename flags).

The two production USER32 replays and i686 host/UI compilation passed.
Twenty-eight temporary old-behavior controls compiled and failed their
behavioral assertions or ASan checks with leak detection enabled. The full
Win16 run (77 tests) and related Win32 run (27 tests) were attempted: this
sandbox blocks LeakSanitizer's ptrace operation and execution of the 32-bit
Watcom/i386 binaries (SIGSYS). Their full sanitizer/runtime gate remains
unqualified; no sanitizer flags were relaxed. Exact commands, results and
all 26 dispositions are in `build/codex/fx-w16r7-report.md` (also copied to
the directive's `build/codex/fx-w16r7.md`). The lead must rerun the blocked
checks outside this sandbox before integration/image qualification.

### Flat-thunk follow-up

Wine 10.0 `krnl386.exe16/thunk.c`, `_loadthunk` (local upstream source,
lines 251–280), resolves the requested partner before checking its thunk
export and checksum. The same sequence is visible in the upstream
[thunk implementation](https://raw.githubusercontent.com/wine-mirror/wine/master/dlls/krnl386.exe16/thunk.c).
Microsoft [Q154093](https://ftp.zx.net.nz/pub/archive/ftp.microsoft.com/MISC/KB/en-us/154/093.HTM)
describes a flat thunk as a specific pair of cooperating DLLs.

The retained LS connection added in this round skipped partner lookup on a
duplicate attach. Consequently, the production fixture's deliberate attach
to `NOSUCH16.DLL` incorrectly succeeded by reusing THKDLL16's slot, so its
refusal-check bit could not be set. Decision: before reusing or detaching an
existing connection, resolve the requested NE name and require its slot to
match the retained partner. Keep the owned reference, duplicate-attach
idempotence, checksum checks and native token acquisition. No QT/FT target
provenance restriction needs relaxing. The dispatcher regression checks a
missing partner and a different loaded partner for both attach and detach,
then verifies that the original table/reference and legitimate detach work.
The regression fails on `62cf75335` at the missing-partner assertion.

With the fix, the dispatcher reaches LeakSanitizer shutdown without a
behavioral assertion or sanitizer finding; the sandbox blocks LSan's
ptrace operation. The full Win16 rerun attempts 77 tests (3 failures,
25 errors from LSan or Watcom SIGSYS); the related Win32 rerun attempts
27 (6 failures from LSan or i386 SIGSYS, 3 skips). Both production USER32
replays pass in an explicit two-test run. No sanitizer settings were
relaxed. The lead must still rerun the production flat-thunk and transfer
applications outside the sandbox; `mask=ff` / exit 31 is not claimed from
this host run. Exact commands and logs are in the worktree report.
