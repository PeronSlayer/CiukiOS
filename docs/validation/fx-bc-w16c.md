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
